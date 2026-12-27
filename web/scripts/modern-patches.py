#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-3.0-or-later
"""Write the Modern factory patches (resources/data/patches_factory/Modern).

The patches and the wavetables they carry are made here from scratch. Run with
surgepy (cmake -DSURGE_BUILD_PYTHON_BINDINGS=ON, target surgepy) and numpy:

    PYTHONPATH=<build>/src/surge-python SURGE_DATA_HOME=resources/data \\
        python3 web/scripts/modern-patches.py [output folder]

"Init Wavetable" is also what a new Vector opens with (src/surge-wclap/Plugin.cpp)
and what Initialize Patch loads.
"""
import math
import struct
import sys
import tempfile
from pathlib import Path
from xml.sax.saxutils import quoteattr

import numpy as np
import surgepy

C = surgepy.constants
ROOT = Path(__file__).resolve().parents[2]
WAVE = 2048
AUTHOR = 'Sonata'
# Not in surgepy.constants: fx_type (SurgeStorage.h), FilterType (sst-filters),
# WaveshaperType (sst-waveshapers).
FX_AIRWINDOWS, LP24, LP12, SOFT_CLIP = 14, 2, 1, 1
# Airwindows Drum Slam: splits three bands and squeezes each (AirWinBaseClass_pluginRegistry.cpp).
DRUM_SLAM = 45
A1, A2, A3, A4 = range(4)
CHORUS = dict(time=0, rate=1, depth=2, feedback=3, lowcut=4, highcut=5, mix=6, width=7)
REVERB2 = dict(predelay=0, size=1, decay=2, diffusion=3, buildup=4, modulation=5, highdamp=6, lowdamp=7, width=8, mix=9)
DISTORTION = dict(pre_gain=0, pre_freq=1, pre_width=2, pre_highcut=3, drive=4, feedback=5, post_gain=6, post_freq=7,
                  post_width=8, post_highcut=9, gain=10, model=11)
# Wavetable oscillator parameters.
POSITION, SKEW_V, SATURATE, FORMANT, SKEW_H, DETUNE, VOICES = range(7)


def table(name, folder, frames):
    """A 16-bit .wt of additive frames, each a list of (harmonic, amplitude)."""
    t = np.arange(WAVE) / WAVE
    data = []
    for partials in frames:
        wave = sum(a * np.sin(2 * math.pi * k * t) for k, a in partials)
        data.append(wave / np.abs(wave).max())
    path = Path(folder) / f'{name}.wt'
    ints = np.round(np.array(data) * 32767).astype('<i2')
    path.write_bytes(b'vawt' + struct.pack('<IHH', WAVE, len(data), 0x4 | 0x8) + ints.tobytes())
    return path


def basic_shapes(folder):
    """Sine, triangle, saw and square, with three steps between neighbors."""
    top = 512
    rolloff = [math.cos(math.pi / 2 * k / (top + 1)) for k in range(top + 1)]
    sine = {1: 1.}
    triangle = {k: (-1) ** (k // 2) * 8 / math.pi ** 2 / k ** 2 for k in range(1, top + 1, 2)}
    saw = {k: 2 / math.pi / k * rolloff[k] for k in range(1, top + 1)}
    square = {k: 4 / math.pi / k * rolloff[k] for k in range(1, top + 1, 2)}
    shapes, frames = [sine, triangle, saw, square], []
    for a, b in zip(shapes, shapes[1:]):
        for step in range(4):
            mix = step / 4
            frames.append([(k, a.get(k, 0) * (1 - mix) + b.get(k, 0) * mix) for k in sorted(set(a) | set(b))])
    return table('Basic Shapes', folder, frames + [sorted(square.items())])


def growl_table(folder):
    """A saw whose vocal formants open from "oo" through "ah" to "ee"."""
    keys = [(300, 800, 2300), (450, 1000, 2500), (750, 1200, 2700), (550, 1900, 2900), (300, 2400, 3300)]
    frames = []
    for i in range(32):
        at = i / 31 * (len(keys) - 1)
        n = min(int(at), len(keys) - 2)
        formants = [x + (y - x) * (at - n) for x, y in zip(keys[n], keys[n + 1])]
        # Harmonics as if of a 55 Hz bass note.
        frames.append([(k, (.12 + sum(g * math.exp(-((k * 55 - f) / w) ** 2) for f, g, w in
                                      zip(formants, (1.6, 1.3, .9), (130, 200, 320)))) / k ** .55 * (1 if k > 1 else 2.2))
                       for k in range(1, 129)])
    return table('Growl Vowels', folder, frames)


def drift_table(folder):
    """Soft organ-like partials that brighten and trade places."""
    frames = []
    for i in range(32):
        p = i / 31
        frames.append([(k, (.5 + .5 * math.cos(2 * math.pi * (p * (k % 5 + 1) * .5 + k * .37))) / k ** (2.1 - 1.1 * p)
                        + (1 if k == 1 else 0)) for k in range(1, 49)])
    return table('Slow Drift', folder, frames)


class Patch:
    def __init__(self, name, comment, macros, polymode=C.pm_poly, voices=16):
        self.name, self.comment, self.macros = name, comment, macros
        self.synth = surgepy.createSurge(48000)
        self.patch = self.synth.getPatch()
        self.scene = self.patch['scene'][0]
        self.set(self.scene['polymode'], polymode)
        self.set(self.patch['polylimit'], voices)
        self.set(self.scene['filterblock_configuration'], C.fc_wide)
        self.envelope(0, attack=.001, decay=1, sustain=1, release=.02)
        self.envelope(1, attack=.001, decay=.4, sustain=0, release=.1)

    def set(self, parameter, value):
        self.synth.setParamVal(parameter, value)

    def settle(self):
        for _ in range(4):
            self.synth.process()

    def osc(self, index, kind, values, level=1., octave=0, table=None, retrigger=False):
        osc = self.scene['osc'][index]
        self.set(osc['type'], kind)
        self.settle()
        if table:
            self.synth.loadWavetable(0, index, str(table))
            self.settle()
        for key, value in values.items():
            self.set(osc['p'][key], value)
        self.set(osc['octave'], octave)
        self.set(osc['retrigger'], int(retrigger))
        self.set(self.scene[f'mute_o{index + 1}'], 0)
        self.set(self.scene[f'level_o{index + 1}'], level)
        return osc['p']

    def envelope(self, index, attack, decay, sustain, release):
        eg = self.scene['adsr'][index]
        for key, seconds in (('a', attack), ('d', decay), ('r', release)):
            self.set(eg[key], max(-8, math.log2(seconds)))
        self.set(eg['s'], sustain)

    def filter(self, kind, hz, resonance=0., envelope=0., keytrack=0., subtype=0):
        unit = self.scene['filterunit'][0]
        self.set(unit['type'], kind)
        self.settle()
        for key, value in (('subtype', subtype), ('cutoff', semitones(hz)), ('resonance', resonance),
                           ('envmod', envelope), ('keytrack', keytrack)):
            self.set(unit[key], value)
        return unit

    def fx(self, slot, kind, names, **values):
        fx = self.patch['fx'][slot]
        self.set(fx['type'], kind)
        self.settle()
        for key, value in values.items():
            self.set(fx['p'][names[key]], value)
        return {key: fx['p'][index] for key, index in names.items()}

    def lfo(self, index, hz, shape=C.lt_sine, sync=False, unipolar=False, deform=0., trigger=1, phase=0.):
        lfo = self.scene['lfo'][index]
        for key, value in (('shape', shape), ('rate', math.log2(hz)), ('deform', deform), ('trigmode', trigger),
                           ('unipolar', int(unipolar)), ('start_phase', phase)):
            self.set(lfo[key], value)
        self.synth.setTempoSync(lfo['rate'], sync)
        return lfo

    def modulate(self, source, target, amount):
        """`amount` in the target's own units."""
        span = self.synth.getParamMax(target) - self.synth.getParamMin(target)
        self.synth.setModDepth01(target, self.synth.getModSource(source), amount / span)

    def macro(self, number, target, amount):
        self.modulate(getattr(C, f'ms_ctrl{number}'), target, amount)

    def level(self, output, voice=0):
        self.set(self.patch['volume'], output)
        self.set(self.scene['vca_level'], voice)

    def save(self, folder):
        self.settle()
        path = Path(folder) / f'{self.name}.fxp'
        self.synth.savePatch(str(path))
        raw = path.read_bytes()
        size, = struct.unpack_from('<I', raw, 64)
        xml = raw[92:92 + size].decode()
        start, end = xml.index('<meta '), xml.index('>', xml.index('<meta ')) + 1
        xml = (xml[:start] + f'<meta name={quoteattr(self.name)} category="Modern" comment={quoteattr(self.comment)}'
               f' author="{AUTHOR}" license="">' + xml[end:])
        for i, label in enumerate(self.macros):
            at = xml.index(f'<entry i="{i}" bipolar=', xml.index('<customcontroller>'))
            stop = xml.index('/>', at)
            entry = xml[at:stop]
            xml = xml[:at] + entry[:entry.index('label=')] + f'label={quoteattr(label)} ' + xml[stop:]
        body = xml.encode()
        name = self.name.encode()[:27].ljust(28, b'\0')
        path.write_bytes(raw[:28] + name + struct.pack('>I', 32 + len(body) + len(raw) - 92 - size)
                         + raw[60:64] + struct.pack('<I', len(body)) + raw[68:92] + body + raw[92 + size:])
        return path


def semitones(hz):
    return 12 * math.log2(hz / 440)


def init(folder):
    p = Patch('Init Wavetable', 'A clean starting point: one saw from a basic-shapes wavetable, an open low-pass filter, '
              'and effects at zero.', ['Position', 'Low-pass', 'Chorus', 'Reverb'])
    osc = p.osc(0, C.ot_wavetable, {POSITION: 8 / 12, DETUNE: .1, VOICES: 1}, table=basic_shapes(folder), retrigger=True)
    # Ready to unmute: the same table an octave down, and a sub sine.
    p.osc(1, C.ot_wavetable, {POSITION: 8 / 12, VOICES: 1}, table=basic_shapes(folder), octave=-1, retrigger=True)
    p.osc(2, C.ot_sine, {}, octave=-1, retrigger=True)
    p.set(p.scene['mute_o2'], 1)
    p.set(p.scene['mute_o3'], 1)
    unit = p.filter(LP24, 20000)
    chorus = p.fx(A1, C.fxt_chorus4, CHORUS, mix=0, lowcut=semitones(120), highcut=semitones(14000))
    reverb = p.fx(A2, C.fxt_reverb2, REVERB2, mix=0, decay=1.2, predelay=-6)
    p.lfo(0, 2, C.lt_tri, sync=True)
    p.macro(1, osc[POSITION], 1 / 3)
    p.macro(2, unit['cutoff'], -84)
    p.macro(3, chorus['mix'], .6)
    p.macro(4, reverb['mix'], .45)
    p.level(-6, 0)
    return p


def supersaw(folder):
    p = Patch('Supersaw', 'Seven-voice unison saws, wide, with a light chorus.', ['Detune', 'Low-pass', 'Release', 'Reverb'])
    one = p.osc(0, C.ot_classic, {0: 0, DETUNE: .18, VOICES: 7})
    two = p.osc(1, C.ot_classic, {0: 0, DETUNE: .11, VOICES: 7}, level=.62, octave=1)
    unit = p.filter(LP12, 13000, keytrack=.3)
    p.set(p.scene['lowcut'], semitones(110))
    p.envelope(0, attack=.004, decay=1, sustain=1, release=.22)
    p.fx(A1, C.fxt_chorus4, CHORUS, mix=.28, depth=.22, rate=-1.3, feedback=.1, lowcut=semitones(200), highcut=semitones(15000), width=3)
    reverb = p.fx(A2, C.fxt_reverb2, REVERB2, mix=.12, decay=1, predelay=-5, highdamp=.3)
    p.macro(1, one[DETUNE], .3)
    p.macro(1, two[DETUNE], .2)
    p.macro(2, unit['cutoff'], -60)
    p.macro(3, p.scene['adsr'][0]['r'], 3.5)
    p.macro(4, reverb['mix'], .35)
    p.level(-3, 1)
    return p


def reese(_):
    p = Patch('Reese Bass', 'Two detuned saws through a moving low-pass over a mono sub.',
              ['Detune', 'Movement', 'Drive', 'Sub'], C.pm_mono_st_fp)
    one = p.osc(0, C.ot_classic, {0: 0, VOICES: 1}, level=.9)
    two = p.osc(1, C.ot_classic, {0: 0, VOICES: 1}, level=.9)
    p.set(p.scene['osc'][0]['pitch'], -.11)
    p.set(p.scene['osc'][1]['pitch'], .11)
    p.osc(2, C.ot_sine, {}, level=.42, retrigger=True)
    # The sub goes to filter 2 (off), past the moving low-pass.
    p.set(p.scene['filterblock_configuration'], C.fc_dual1)
    for n, route in ((1, 0), (2, 0), (3, 2)):
        p.set(p.scene[f'route_o{n}'], route)
    unit = p.filter(LP24, 1500, resonance=.18, keytrack=.4)
    p.lfo(0, .5, C.lt_sine, sync=True, trigger=0)
    p.modulate(C.ms_lfo1, unit['cutoff'], 11)
    p.set(p.scene['wsunit']['type'], SOFT_CLIP)
    p.set(p.scene['portamento'], -4)
    p.envelope(0, attack=.004, decay=1, sustain=1, release=.08)
    p.macro(1, p.scene['osc'][0]['pitch'], -.3)
    p.macro(1, p.scene['osc'][1]['pitch'], .3)
    p.macro(2, unit['cutoff'], 24)
    p.macro(3, p.scene['wsunit']['drive'], 15)
    p.macro(3, p.scene['vca_level'], -11)
    p.macro(4, p.scene['level_o3'], .2)
    p.level(-3, 7)
    return p


def growl(folder):
    p = Patch('Growl Bass', 'One LFO moves the wavetable position and the filter, into distortion and three-band compression.',
              ['Vowel', 'Rate', 'Drive', 'Squash'], C.pm_mono_st_fp)
    osc = p.osc(0, C.ot_wavetable, {POSITION: .12, VOICES: 1}, table=growl_table(folder), retrigger=True)
    p.osc(1, C.ot_sine, {}, level=.4, retrigger=True)
    p.set(p.scene['filterblock_configuration'], C.fc_dual1)
    p.set(p.scene['route_o1'], 0)
    p.set(p.scene['route_o2'], 2)
    unit = p.filter(LP24, 500, resonance=.4, keytrack=.3)
    lfo = p.lfo(0, 4, C.lt_sine, sync=True, unipolar=True, phase=.75)
    p.modulate(C.ms_lfo1, osc[POSITION], .7)
    p.modulate(C.ms_lfo1, unit['cutoff'], 40)
    p.envelope(0, attack=.004, decay=1, sustain=1, release=.06)
    drive = p.fx(A1, C.fxt_distortion, DISTORTION, drive=9, feedback=0, gain=-6, model=0, pre_gain=3, pre_freq=semitones(900),
                 pre_highcut=70, post_highcut=semitones(9000))
    p.fx(A2, FX_AIRWINDOWS, {'effect': 0}, effect=DRUM_SLAM)
    slam = p.fx(A2, FX_AIRWINDOWS, {'effect': 0, 'drive': 1, 'output': 2, 'mix': 3}, drive=.25, output=.7, mix=.65)
    p.macro(1, osc[POSITION], .3)
    p.macro(2, lfo['rate'], 2)
    p.macro(3, drive['drive'], 12)
    p.macro(3, drive['gain'], -6)
    p.macro(4, slam['mix'], .35)
    p.level(-3, 4)
    return p


def pluck(folder):
    p = Patch('Pluck', 'A short filter envelope and a small reverb.', ['Brightness', 'Decay', 'Detune', 'Reverb'])
    osc = p.osc(0, C.ot_wavetable, {POSITION: 9 / 12, DETUNE: .08, VOICES: 2}, table=basic_shapes(folder), retrigger=True)
    p.osc(1, C.ot_classic, {0: 0, VOICES: 1}, level=.45, octave=1, retrigger=True)
    unit = p.filter(LP24, 260, resonance=.12, envelope=52, keytrack=.5)
    p.envelope(0, attack=.001, decay=.55, sustain=0, release=.25)
    p.envelope(1, attack=.001, decay=.22, sustain=0, release=.2)
    p.set(p.scene['vca_velsense'], -9)
    reverb = p.fx(A1, C.fxt_reverb2, REVERB2, mix=.16, decay=-.2, size=-.5, predelay=-7, highdamp=.35)
    p.macro(1, unit['cutoff'], 30)
    p.macro(2, p.scene['adsr'][0]['d'], 2)
    p.macro(2, p.scene['adsr'][1]['d'], 2)
    p.macro(3, osc[DETUNE], .25)
    p.macro(4, reverb['mix'], .35)
    p.level(-2, 2)
    return p


def future(_):
    p = Patch('Future Chords', 'Wide unison saws with an LFO shaping the volume on every beat.', ['Pump', 'Low-pass', 'Detune', 'Reverb'])
    one = p.osc(0, C.ot_classic, {0: 0, DETUNE: .22, VOICES: 7})
    two = p.osc(1, C.ot_classic, {0: -.35, DETUNE: .16, VOICES: 5}, level=.6, octave=-1)
    unit = p.filter(LP12, 9000, resonance=.08, keytrack=.2)
    p.set(p.scene['lowcut'], semitones(90))
    p.envelope(0, attack=.004, decay=1, sustain=1, release=.12)
    # A scene LFO that follows the song position, so the pump sits on the beat.
    p.lfo(6, 2, C.lt_ramp, sync=True, unipolar=True, trigger=0)
    p.modulate(C.ms_slfo1, p.scene['vca_level'], -26)
    p.fx(A1, C.fxt_chorus4, CHORUS, mix=.2, depth=.2, lowcut=semitones(200), highcut=semitones(15000), width=4)
    reverb = p.fx(A2, C.fxt_reverb2, REVERB2, mix=.14, decay=.8, predelay=-5, highdamp=.3)
    p.macro(1, p.scene['lfo'][6]['magnitude'], .6)
    p.set(p.scene['lfo'][6]['magnitude'], .75)
    p.macro(2, unit['cutoff'], -50)
    p.macro(3, one[DETUNE], .3)
    p.macro(3, two[DETUNE], .2)
    p.macro(4, reverb['mix'], .35)
    p.level(-3, 7)
    return p


def pad(folder):
    p = Patch('Wavetable Pad', 'A slow sweep through the wavetable, with chorus and a long reverb.', ['Position', 'Low-pass', 'Chorus', 'Space'])
    one = p.osc(0, C.ot_wavetable, {POSITION: .15, DETUNE: .12, VOICES: 4}, table=drift_table(folder))
    two = p.osc(1, C.ot_wavetable, {POSITION: .45, DETUNE: .09, VOICES: 3}, table=drift_table(folder), level=.55, octave=1)
    unit = p.filter(LP12, 5200, keytrack=.3)
    p.envelope(0, attack=.9, decay=2, sustain=.9, release=2.4)
    p.lfo(0, .06, C.lt_tri, unipolar=True)
    p.modulate(C.ms_lfo1, one[POSITION], .6)
    p.modulate(C.ms_lfo1, two[POSITION], .4)
    chorus = p.fx(A1, C.fxt_chorus4, CHORUS, mix=.4, depth=.35, rate=-1.7, lowcut=semitones(150), highcut=semitones(12000), width=4)
    reverb = p.fx(A2, C.fxt_reverb2, REVERB2, mix=.38, decay=2.6, size=.4, predelay=-4, modulation=.6, highdamp=.35)
    p.macro(1, one[POSITION], .4)
    p.macro(1, two[POSITION], .4)
    p.macro(2, unit['cutoff'], -42)
    p.macro(3, chorus['mix'], .5)
    p.macro(4, reverb['mix'], .4)
    p.level(-8, 0)
    return p


def sub(_):
    p = Patch('Sub', 'A clean mono sine with no effects.', ['Attack', 'Release', 'Glide', 'Harmonics'], C.pm_mono_st_fp)
    osc = p.osc(0, C.ot_sine, {}, retrigger=True)
    p.set(p.scene['width'], 0)
    p.envelope(0, attack=.004, decay=1, sustain=1, release=.06)
    p.set(p.scene['portamento'], -8)
    p.macro(1, p.scene['adsr'][0]['a'], 6)
    p.macro(2, p.scene['adsr'][0]['r'], 5)
    p.macro(3, p.scene['portamento'], 6)
    p.macro(4, osc[1], .5)
    p.level(-3, 0)
    return p


PATCHES = [init, supersaw, reese, growl, pluck, future, pad, sub]

if __name__ == '__main__':
    target = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / 'resources/data/patches_factory/Modern'
    target.mkdir(parents=True, exist_ok=True)
    with tempfile.TemporaryDirectory() as work:
        for make in PATCHES:
            print(make(work).save(target))
