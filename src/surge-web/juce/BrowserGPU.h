// SPDX-License-Identifier: GPL-3.0-or-later
// Included inside namespace juce. JUCE computes clipped path and glyph coverage.
// Send instanced rectangles and brush data directly from WASM to WebGPU.
struct BrowserBatch
{
    struct SpanRect
    {
        uint16_t x, y, w, h;
        uint32_t colour, brush;
    };
    struct Brush
    {
        uint32_t kind, offset, width, height;
        float xx, xy, x0, yx, yy, y0;
    };
    static_assert(sizeof(SpanRect) == 16 && sizeof(Brush) == 40);
    std::vector<SpanRect> spans;
    std::vector<Brush> brushes;
    std::vector<uint32_t> texels;
    // Boundaries between source-over, replace, push layer and pop layer.
    struct Command { uint32_t start, op; float opacity; };
    std::vector<Command> commands;

    void command(uint32_t op, float opacity = 1)
    {
        commands.push_back({uint32_t(spans.size()), op, opacity});
    }

    void submit(const String &id)
    {
        if (spans.empty()) return;
        EM_ASM({ SurgeWorkerCanvas.submitted(UTF8ToString($0)); }, id.toRawUTF8());
        MAIN_THREAD_EM_ASM({
            VectorGPU.paint(SurgeHost.canvas(UTF8ToString($0)), HEAPU8,
                            $1, $2, $3, $4, $5, $6, $7, $8);
        }, id.toRawUTF8(), spans.data(), spans.size(), brushes.data(), brushes.size(),
           texels.data(), texels.size(), commands.data(), commands.size());

        spans.clear();
        brushes.clear();
        texels.clear();
        commands.clear();
    }

    struct Writer
    {
        BrowserBatch &batch;
        PixelARGB colour;
        uint32_t brush = 0;
        int row = 0;
        void setEdgeTableYPos(int y) { row = y; }
        void handleEdgeTablePixel(int x, int a) { handleEdgeTableLine(x, 1, a); }
        void handleEdgeTablePixelFull(int x) { handleEdgeTableLine(x, 1, 255); }
        void handleEdgeTableLineFull(int x, int w) { handleEdgeTableLine(x, w, 255); }
        void handleEdgeTableLine(int x, int w, int a) { handleEdgeTableRectangle(x, row, w, 1, a); }
        void handleEdgeTableRectangleFull(int x, int y, int w, int h)
        {
            handleEdgeTableRectangle(x, y, w, h, 255);
        }
        void handleEdgeTableRectangle(int x, int y, int w, int h, int alpha)
        {
            auto c = colour;
            if (alpha < 255) c.multiplyAlpha(alpha);
            batch.spans.push_back({uint16_t(x), uint16_t(y), uint16_t(w), uint16_t(h),
                                   c.getNativeARGB(), brush});
        }
    };
};

struct BrowserGraphicsState : RenderingHelpers::SavedStateBase<BrowserGraphicsState>
{
    BrowserBatch &batch;
    Font font{FontOptions{}};
    Rectangle<int> bounds;
    BrowserGraphicsState(BrowserBatch &b, Rectangle<int> r)
        : SavedStateBase(r), batch(b), bounds(r) {}
    Rectangle<int> getMaximumBounds() const { return bounds; }
    std::unique_ptr<BrowserGraphicsState> beginTransparencyLayer(float opacity)
    {
        batch.command(2, opacity);
        return std::make_unique<BrowserGraphicsState>(*this);
    }
    void endTransparencyLayer(BrowserGraphicsState &) { batch.command(3); }

    template <class Iterator>
    void fillWithSolidColour(Iterator &it, PixelARGB c, bool replace) const
    {
        replace = replace && c.getAlpha() != 255;
        if (replace) batch.command(1);
        BrowserBatch::Writer writer{batch, c};
        it.iterate(writer);
        if (replace) batch.command(0);
    }

    template <class Iterator>
    void fillWithGradient(Iterator &it, ColourGradient &g, const AffineTransform &t, bool) const
    {
        const auto d = g.point2 - g.point1;
        const auto s = 1.f / std::max(1.e-9f, d.x*d.x + d.y*d.y);
        const auto m = t.inverted().translated(-g.point1).followedBy(
            AffineTransform(d.x*s, d.y*s, 0, -d.y*s, d.x*s, 0));
        constexpr unsigned n = 256;
        PixelARGB table[n];
        g.createLookupTable(table, n);
        batch.brushes.push_back({g.isRadial ? 2u : 1u, uint32_t(batch.texels.size()), n, 1,
                                 m.mat00, m.mat01, m.mat02, m.mat10, m.mat11, m.mat12});
        for (auto p : table) batch.texels.push_back(p.getNativeARGB());
        BrowserBatch::Writer writer{batch, Colours::white.getPixelARGB(), uint32_t(batch.brushes.size())};
        it.iterate(writer);
    }

    template <class Iterator>
    void renderImageTransformed(Iterator &it, const Image &src, int alpha, const AffineTransform &t,
                                Graphics::ResamplingQuality, bool tiled) const
    {
        const auto m = t.inverted();
        Image::BitmapData pixels(src, Image::BitmapData::readOnly);
        batch.brushes.push_back({tiled ? 4u : 3u, uint32_t(batch.texels.size()),
                                 uint32_t(pixels.width), uint32_t(pixels.height),
                                 m.mat00, m.mat01, m.mat02, m.mat10, m.mat11, m.mat12});
        for (int y = 0; y < pixels.height; ++y)
            for (int x = 0; x < pixels.width; ++x)
                batch.texels.push_back(pixels.getPixelColour(x, y).getPixelARGB().getNativeARGB());
        BrowserBatch::Writer writer{batch, Colours::white.withAlpha(uint8(alpha)).getPixelARGB(),
                                    uint32_t(batch.brushes.size())};
        it.iterate(writer);
    }
    template <class Iterator>
    void renderImageUntransformed(Iterator &it, const Image &src, int alpha, int x, int y, bool tiled) const
    {
        renderImageTransformed(it, src, alpha, AffineTransform::translation(float(x), float(y)),
                               Graphics::lowResamplingQuality, tiled);
    }
};

struct BrowserGPUContext final : RenderingHelpers::StackBasedLowLevelGraphicsContext<BrowserGraphicsState>
{
    BrowserGPUContext(BrowserBatch &batch, Rectangle<int> bounds)
        : StackBasedLowLevelGraphicsContext(new BrowserGraphicsState(batch, bounds)) {}
    std::unique_ptr<ImageType> getPreferredImageTypeForTemporaryImages() const override
    {
        return std::make_unique<SoftwareImageType>();
    }
};
