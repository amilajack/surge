// SPDX-License-Identifier: GPL-3.0-or-later
#include "SurgeSynthProcessor.h"
#include "SurgeSynthEditor.h"
#include "SurgeGUIEditor.h"
#include "PatchDB.h"
#include "PatchFileValidation.h"
#include "dsp/effects/ConvolutionKernelWorker.h"
#include "dsp/effects/EffectRetirementWorker.h"
#include "dsp/modulators/FormulaModulationHelper.h"
#include <emscripten.h>
#include <emscripten/eventloop.h>
#include <emscripten/heap.h>
#include <emscripten/threading.h>
#include <pthread.h>
#include <cstdio>
extern "C" void surge_dispatch_messages();
void surge_attach_audio(SurgeSynthProcessor *);
void surge_poll_audio_startup();
void surge_attach_wavetables(SurgeSynthProcessor *);
void surge_attach_wam(SurgeSynthProcessor *);
void surge_poll_wavetables();
#if SURGE_WCLAP_UI
// BrowserWclapUi.cpp: this editor is the webview page of the Surge XT WCLAP.
void surge_wclap_ui_attach(SurgeSynthProcessor *, SurgeSynthEditor *);
void surge_wclap_ui_pump();
#endif
static SurgeSynthProcessor *browserProcessor{};
#if SURGE_WCLAP_UI
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_ui_thread_is_worker()
{
    return !emscripten_is_main_browser_thread();
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_worker_canvas_count()
{
    // clang-format off
    return EM_ASM_INT({ return globalThis.SurgeWorkerCanvas?.count() ?? 0; });
    // clang-format on
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_worker_paint_calls()
{
    // clang-format off
    return EM_ASM_INT({ return globalThis.SurgeWorkerCanvas?.paints() ?? 0; });
    // clang-format on
}
#endif
extern "C" EMSCRIPTEN_KEEPALIVE double surge_browser_formula_live_compilations()
{
    return browserProcessor ? static_cast<double>(browserProcessor->surge->storage.formulaGlobalData
                                                     ->audioFunctions.liveCompilations.load()) : -1.;
}
extern "C" EMSCRIPTEN_KEEPALIVE double surge_browser_formula_live_adoptions()
{
    return browserProcessor ? static_cast<double>(browserProcessor->surge->storage.formulaGlobalData
                                                     ->audioFunctions.liveAdoptions.load()) : -1.;
}
extern "C" EMSCRIPTEN_KEEPALIVE double surge_browser_formula_compilation_count()
{
    return browserProcessor
               ? static_cast<double>(browserProcessor->surge->storage.formulaGlobalData
                                         ->audioFunctions.compilationAttempts.load(std::memory_order_relaxed))
               : -1.;
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_active_voices()
{
    return browserProcessor ? browserProcessor->surge->storage.activeVoiceCount.load() : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE double surge_browser_wasm_memory_bytes()
{
    return static_cast<double>(emscripten_get_heap_size());
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_effects_retired()
{
    return browserProcessor ? browserProcessor->surge->browserEffectRetirement->retired() : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_effects_constructed()
{
    return browserProcessor ? browserProcessor->surge->browserConstructedEffects.load() : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_airwindows_adoptions()
{
    return browserProcessor ? browserProcessor->surge->browserAirwindowsAdoptions.load() : 0;
}
unsigned surge_airwindows_realtime_constructions();
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_airwindows_realtime_constructions()
{
    return surge_airwindows_realtime_constructions();
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_convolution_applied()
{
    return browserProcessor ? browserProcessor->surge->storage.browserConvolutionWorker->applied() : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE unsigned surge_browser_convolution_reload_applied(int slot)
{
    return browserProcessor && slot >= 0 && slot < n_fx_slots
        ? browserProcessor->surge->storage.browserConvolutionWorker->appliedForSlot(n_fx_slots + slot) : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_scene()
{
    return browserProcessor ? browserProcessor->surge->storage.getPatch().scene_active.val.i : -1;
}
// JUCE asks for fallback fonts when no loaded face has a glyph; the page fetches
// them once, writes them to /fonts/fallback, then calls surge_browser_fonts_added.
// Diagnostic: shaped glyphs of the text that resolve to the missing glyph (0).
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_missing_glyphs(const char *text)
{
    juce::GlyphArrangement arrangement;
    arrangement.addLineOfText(juce::FontOptions(14.f), juce::String::fromUTF8(text), 0.f, 0.f);
    int missing = 0;
    for (int i = 0; i < arrangement.getNumGlyphs(); ++i)
        if (!arrangement.getGlyph(i).isWhitespace() && arrangement.getGlyph(i).getGlyphIndex() == 0)
            ++missing;
    return missing;
}
extern "C" int surge_browser_font_generation;
extern "C" EMSCRIPTEN_KEEPALIVE void surge_browser_fonts_added()
{
    juce::Typeface::scanFolderForFonts(juce::File("/fonts/fallback"));
    ++surge_browser_font_generation; // Reshape text that was drawn with missing-glyph boxes.
    for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
        juce::ComponentPeer::getPeer(i)->getComponent().repaint();
}
// The standalone editor is created directly, so it is not the processor's active editor.
static SurgeSynthEditor *browserEditor{};
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_skin_controls()
{
    static std::string result;
    auto *gui = browserEditor ? browserEditor->browserGUIEditor() : nullptr;
    result = gui ? gui->browserSkinControls() : "[]";
    return result.c_str();
}
// Diagnostic: titles of every item in open popup menus, including disabled
// informational items that JUCE hides from assistive technology.
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_open_menu_texts()
{
    static std::string result;
    juce::StringArray titles;
    std::function<void(juce::Component &)> walk = [&](juce::Component &component) {
        if (auto *handler = component.getAccessibilityHandler())
            if (auto title = handler->getTitle(); title.isNotEmpty())
                titles.add(title);
        for (auto *child : component.getChildren())
            walk(*child);
    };
    auto &desktop = juce::Desktop::getInstance();
    for (int i = 0; i < desktop.getNumComponents(); ++i)
        if (auto *component = desktop.getComponent(i); component && component->getAccessibilityHandler() &&
            component->getAccessibilityHandler()->getRole() == juce::AccessibilityRole::popupMenu)
            walk(*component);
    result = juce::JSON::toString(juce::var(titles), true).toStdString();
    return result.c_str();
}
// Loads a factory tuning file through the Tuning menu's own loaders.
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_load_tuning(const char *path)
{
    auto *gui = browserEditor ? browserEditor->browserGUIEditor() : nullptr;
    if (!gui || !path) return 0;
    const fs::path file(path);
    const auto extension = file.extension().string();
    if (extension == ".scl") gui->loadSCLFile(file);
    else if (extension == ".kbm") gui->loadKBMFile(file);
    else return 0;
    return 1;
}
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_validate_file(const char *path)
{
    static std::string error;
    Surge::PatchStorage::validateUserFile(fs::path(path), error);
    return error.c_str();
}
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_validate_patch(const char *path)
{
    static std::string error;
    std::vector<char> data;
    Surge::PatchStorage::readValidatedPatch(fs::path(path), data, error);
    return error.c_str();
}
static int requestedPatch = -1, requestToken = 0;
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_control_state()
{
    // Main-thread diagnostics: read only atomic handoff fields, never mutable
    // patch strings while a loader may own them.
    static char result[256];
    if (!browserProcessor) return "null";
    const auto &s = *browserProcessor->surge;
    std::snprintf(result, sizeof(result),
                  "{\"queued\":%d,\"requested\":%d,\"token\":%d,\"ready\":%d,"
                  "\"halted\":%d,\"audioActive\":%d,\"loaderRequested\":%d,\"loaderPending\":%d,"
                  "\"engineGate\":%d,\"audioReleasing\":%d}",
                  s.patchid_queue.load(), requestedPatch, requestToken, s.browserReadyPatch.load(),
                  int(s.halt_engine.load()), int(s.audio_processing_active.load()),
                  int(s.browserPatchLoadRequested.load()), int(s.browserPatchLoadPending.load()),
                  s.browserEngineGate.load(), int(s.browserAudioReleasing.load()));
    return result;
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_patch_count()
{
    return browserProcessor ? browserProcessor->surge->storage.patch_list.size() : 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE const char *surge_browser_patch_name()
{
    // Main-thread API: keep a stable snapshot while the loader owns the patch.
    // A new loader can only be started by this thread's later event-loop turn.
    static std::string name;
    if (browserProcessor && !browserProcessor->surge->halt_engine.load(std::memory_order_acquire))
        name = browserProcessor->surge->storage.getPatch().name;
    return name.c_str();
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_search_count(const char *query)
{
    if (!browserProcessor) return -1;
    auto &storage = browserProcessor->surge->storage;
    storage.initializePatchDb();
    if (!storage.patchDBInitialized || storage.patchDB->numberOfJobsOutstanding() > 0) return -1;
    return storage.patchDB->queryFromQueryString(query).size();
}
extern "C" EMSCRIPTEN_KEEPALIVE int surge_browser_request_patch(const char *path)
{
    if (!browserProcessor) return 0;
    auto &s = *browserProcessor->surge;
    for (int i = 0; i < s.storage.patch_list.size(); ++i)
        if (s.storage.patch_list[i].path.u8string() == path)
        {
            s.patchid_queue = i;
            return 1;
        }
    return 0;
}
extern "C" EMSCRIPTEN_KEEPALIVE void surge_browser_patch_prepared(int id, int token, int success,
                                                                 const char *error)
{
    if (!browserProcessor || token != requestToken) return;
    auto &s = *browserProcessor->surge;
    if (s.patchid_queue.load() != id) return;
    if (success)
    {
        s.browserReadyPatch.store(id, std::memory_order_release);
        MAIN_THREAD_EM_ASM({ SurgeBrowser.reportFile(""); });
    }
    else
    {
        s.patchid_queue.compare_exchange_strong(id, -1);
        requestedPatch = -1;
        s.browserReadyPatch.store(-1, std::memory_order_release);
        s.refresh_editor = true;
        // clang-format off
        MAIN_THREAD_EM_ASM({ SurgeBrowser.reportFile('Patch download failed; current patch retained. ' + UTF8ToString($0)); }, error);
        // clang-format on
    }
}
static void prepareQueuedPatch()
{
    auto &s = *browserProcessor->surge;
    if (s.storage.browserFavoritesRefreshPending &&
        s.storage.patchDB->numberOfJobsOutstanding() == 0)
    {
        std::unique_lock<std::mutex> guard(s.patchLoadSpawnMutex, std::try_to_lock);
        if (guard.owns_lock() && !s.halt_engine.load(std::memory_order_acquire))
        {
            s.storage.refresh_patchlist();
            s.refresh_editor = true;
        }
    }
    s.storage.initializePatchDb();
    if (s.storage.browserConvolutionErrors.exchange(0, std::memory_order_acq_rel))
        s.storage.reportError("Unable to prepare the edited impulse response. The previous kernel remains active.",
                              "Convolution Error");
    const int id = s.patchid_queue.load();
    if (id != requestedPatch)
    {
        requestedPatch = id;
        ++requestToken;
        s.browserReadyPatch.store(-1, std::memory_order_release);
        if (id >= 0 && id < s.storage.patch_list.size())
        {
            const auto path = s.storage.patch_list[id].path.u8string();
            MAIN_THREAD_EM_ASM(
                {
                    SurgeBrowser.reportFile("Loading selected patch...");
                    SurgeFactory.prepare($0, $1, UTF8ToString($2));
                },
                id, requestToken, path.c_str());
        }
    }
    // Compile formula edits here, never in a callback. A loader owns the patch
    // while the engine is halted; its preparation also covers its formulas.
    if (!s.halt_engine.load(std::memory_order_acquire))
        Surge::Formula::publishLiveEdits(&s.storage);
    s.processAudioThreadOpsWhenAudioEngineUnavailable();
    // Maintain the committed snapshot even if the API's first read occurs
    // while a background loader owns the mutable patch string.
    surge_browser_patch_name();
}
static void paintEditor()
{
    for (int i = 0; i < juce::ComponentPeer::getNumPeers(); ++i)
        juce::ComponentPeer::getPeer(i)->performAnyPendingRepaintsNow();
}
static void pumpControls(void *)
{
#if SURGE_WCLAP_UI
    // Phase tracing is a standalone diagnostic. Proxying seven such calls on
    // every WCLAP control tick would needlessly wake the DAW's page thread.
#define SURGE_CONTROL_PHASE(name) ((void)0)
#else
#define SURGE_CONTROL_PHASE(name) MAIN_THREAD_EM_ASM({ SurgeRuntime.phase(name); })
#endif
    SURGE_CONTROL_PHASE('messages');
    surge_dispatch_messages();
    SURGE_CONTROL_PHASE('audio-startup');
    surge_poll_audio_startup();
    SURGE_CONTROL_PHASE('patch');
    prepareQueuedPatch();
    SURGE_CONTROL_PHASE('effect-construction');
    browserProcessor->surge->prepareBrowserEffects();
    SURGE_CONTROL_PHASE('wavetable');
    surge_poll_wavetables();
#if SURGE_WCLAP_UI
    surge_wclap_ui_pump();
    // A nested webview's worker can keep receiving events while its animation
    // frames are throttled. Flush dirty rectangles on the existing UI tick.
    if (EM_ASM_INT({ return !globalThis.surgePageHidden; }))
        paintEditor();
#endif
    SURGE_CONTROL_PHASE('idle');
#undef SURGE_CONTROL_PHASE
}
int main()
{
    setenv("JUCE_FONT_PATH", "/fonts", 1);
    setenv("HOME", "/user", 1);
    juce::File("/user").createDirectory();
    juce::File("/factory").createDirectory();
    static juce::ScopedJuceInitialiser_GUI init;
    juce::AudioProcessor::setTypeOfNextNewPlugin(juce::AudioProcessor::wrapperType_Standalone);
    static SurgeSynthProcessor processor;
    browserProcessor = &processor;
    surge_attach_audio(&processor);
    surge_attach_wavetables(&processor);
    surge_attach_wam(&processor);
    static std::unique_ptr<juce::AudioProcessorEditor> editor(processor.createEditor());
    browserEditor = dynamic_cast<SurgeSynthEditor *>(editor.get());
#if SURGE_WCLAP_UI
    MAIN_THREAD_EM_ASM({ SurgeWclapPage.setWorker(PThread.pthreads[$0]); }, pthread_self());
#endif
    editor->addToDesktop(0);
    editor->setVisible(true);
#if SURGE_WCLAP_UI
    surge_wclap_ui_attach(&processor, browserEditor);
#endif
    // Keep engine handoffs and JUCE messages independent of page visibility.
    pumpControls(nullptr);
    emscripten_set_interval(pumpControls, 16, nullptr);
#if !SURGE_WCLAP_UI
    emscripten_set_main_loop(paintEditor, 0, false);
#endif
}
