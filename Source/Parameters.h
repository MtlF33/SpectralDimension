// Spectral Dimension — parameter management.
// Every ID below is saved in DAW projects and presets: NEVER rename or remove one, NEVER reorder a choice list.
// New parameters / choices are only ever appended (with a higher ParameterID version).
#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

namespace sd
{
    // Version of the saved state layout (stored in the plugin state; used for migrations).
    inline constexpr int kStateVersion = 1;

    // Version number given to the parameters of the first release (needed by AU / VST3 hosts).
    inline constexpr int kParamVersion = 1;

    namespace id
    {
        // A. Reverb engine
        inline constexpr const char* mode       = "mode";
        // B. Main controls
        inline constexpr const char* size       = "size";
        inline constexpr const char* decay      = "decay";
        inline constexpr const char* predelay   = "predelay";
        inline constexpr const char* density    = "density";
        inline constexpr const char* diffusion  = "diffusion";
        inline constexpr const char* width      = "width";
        inline constexpr const char* damping    = "damping";
        inline constexpr const char* modulation = "modulation";
        inline constexpr const char* mix        = "mix";
        inline constexpr const char* lowCut     = "lowcut";
        inline constexpr const char* highCut    = "highcut";
        inline constexpr const char* output     = "output";
        // C. Spectral section
        inline constexpr const char* specLow    = "speclow";
        inline constexpr const char* specMid    = "specmid";
        inline constexpr const char* specHigh   = "spechigh";
        inline constexpr const char* specFreeze = "specfreeze";
        inline constexpr const char* specShift  = "specshift";
        inline constexpr const char* dynFilter  = "dynfilter";
        inline constexpr const char* specSpread = "specspread";
        // D. Modulation engine
        inline constexpr const char* lfoRate    = "lforate";
        inline constexpr const char* lfoSync    = "lfosync";
        inline constexpr const char* lfoNote    = "lfonote";
        inline constexpr const char* lfoShape   = "lfoshape";
        inline constexpr const char* modSize    = "modsize";
        inline constexpr const char* modDiff    = "moddiff";
        inline constexpr const char* modSpec    = "modspec";
        // E. Creative modules (each one on/off + amount)
        inline constexpr const char* freeze     = "freeze";
        inline constexpr const char* shimmerOn  = "shimmeron";
        inline constexpr const char* shimmer    = "shimmer";
        inline constexpr const char* shimmerInt = "shimmerint";
        inline constexpr const char* crushOn    = "crushon";
        inline constexpr const char* crush      = "crush";
        inline constexpr const char* reverseOn  = "reverseon";
        inline constexpr const char* reverse    = "reverse";
        inline constexpr const char* infinity   = "infinity";
        inline constexpr const char* bypass     = "bypass";
    }

    // Stored by index: append only.
    inline const juce::StringArray modeNames     { "ROOM", "HALL", "PLATE", "CLOUD", "INFINITE", "SPECTRAL" };
    inline const juce::StringArray lfoNoteNames  { "4/1", "2/1", "1/1", "1/2", "1/2T", "1/4D", "1/4", "1/4T",
                                                   "1/8D", "1/8", "1/8T", "1/16" };
    inline const juce::StringArray lfoShapeNames { "Sine", "Triangle", "Random" };
    inline const juce::StringArray intervalNames { "+12", "+7", "+19", "+24", "-12", "+5" };

    inline juce::AudioProcessorValueTreeState::ParameterLayout createLayout()
    {
        using namespace juce;
        using Float  = AudioParameterFloat;
        using Choice = AudioParameterChoice;
        using Bool   = AudioParameterBool;
        using Attr   = AudioParameterFloatAttributes;

        auto pid = [] (const char* name) { return ParameterID { name, kParamVersion }; };

        auto pct = Attr().withStringFromValueFunction ([] (float v, int) { return String (roundToInt (v * 100.0f)) + " %"; });
        auto ms  = Attr().withStringFromValueFunction ([] (float v, int) { return String (v, v < 100.0f ? 1 : 0) + " ms"; });
        auto sec = Attr().withStringFromValueFunction ([] (float v, int) { return v < 0.9995f ? String (roundToInt (v * 1000.0f)) + " ms"
                                                                                          : String (v, 2) + " s"; });
        auto hz  = Attr().withStringFromValueFunction ([] (float v, int) { return v < 1000.0f ? String (roundToInt (v)) + " Hz"
                                                                                             : String (v / 1000.0f, 1) + " kHz"; });
        auto db  = Attr().withStringFromValueFunction ([] (float v, int) { return String (v, 1) + " dB"; });
        auto st  = Attr().withStringFromValueFunction ([] (float v, int) { return (v > 0 ? "+" : "") + String (v, 1) + " st"; });

        auto skewed = [] (float lo, float hi, float centre) { NormalisableRange<float> r (lo, hi); r.setSkewForCentre (centre); return r; };

        std::vector<std::unique_ptr<RangedAudioParameter>> p;

        p.push_back (std::make_unique<Choice> (pid (id::mode), "Mode", modeNames, 1));

        p.push_back (std::make_unique<Float> (pid (id::size),       "Size",       NormalisableRange<float> (0.0f, 1.0f), 0.55f, pct));
        p.push_back (std::make_unique<Float> (pid (id::decay),      "Decay",      skewed (0.1f, 30.0f, 2.5f), 2.8f, sec));
        p.push_back (std::make_unique<Float> (pid (id::predelay),   "Pre-Delay",  skewed (0.0f, 500.0f, 60.0f), 20.0f, ms));
        p.push_back (std::make_unique<Float> (pid (id::density),    "Density",    NormalisableRange<float> (0.0f, 1.0f), 0.7f, pct));
        p.push_back (std::make_unique<Float> (pid (id::diffusion),  "Diffusion",  NormalisableRange<float> (0.0f, 1.0f), 0.75f, pct));
        p.push_back (std::make_unique<Float> (pid (id::width),      "Width",      NormalisableRange<float> (0.0f, 1.5f), 1.0f, pct));
        p.push_back (std::make_unique<Float> (pid (id::damping),    "Damping",    NormalisableRange<float> (0.0f, 1.0f), 0.35f, pct));
        p.push_back (std::make_unique<Float> (pid (id::modulation), "Modulation", NormalisableRange<float> (0.0f, 1.0f), 0.3f, pct));
        p.push_back (std::make_unique<Float> (pid (id::mix),        "Mix",        NormalisableRange<float> (0.0f, 1.0f), 0.3f, pct));
        p.push_back (std::make_unique<Float> (pid (id::lowCut),     "Low Cut",    skewed (20.0f, 1000.0f, 150.0f), 120.0f, hz));
        p.push_back (std::make_unique<Float> (pid (id::highCut),    "High Cut",   skewed (1000.0f, 20000.0f, 6000.0f), 16000.0f, hz));
        p.push_back (std::make_unique<Float> (pid (id::output),     "Output",     NormalisableRange<float> (-24.0f, 12.0f), 0.0f, db));

        p.push_back (std::make_unique<Float> (pid (id::specLow),    "Spectral Low",    NormalisableRange<float> (-12.0f, 12.0f), 0.0f, db));
        p.push_back (std::make_unique<Float> (pid (id::specMid),    "Spectral Mid",    NormalisableRange<float> (-12.0f, 12.0f), 0.0f, db));
        p.push_back (std::make_unique<Float> (pid (id::specHigh),   "Spectral High",   NormalisableRange<float> (-12.0f, 12.0f), 0.0f, db));
        p.push_back (std::make_unique<Bool>  (pid (id::specFreeze), "Spectral Freeze", false));
        p.push_back (std::make_unique<Float> (pid (id::specShift),  "Spectral Shift",  NormalisableRange<float> (-12.0f, 12.0f), 0.0f, st));
        p.push_back (std::make_unique<Float> (pid (id::dynFilter),  "Dynamic Filter",  NormalisableRange<float> (-1.0f, 1.0f), 0.0f, pct));
        p.push_back (std::make_unique<Float> (pid (id::specSpread), "Spectral Spread", NormalisableRange<float> (0.0f, 1.0f), 0.0f, pct));

        p.push_back (std::make_unique<Float>  (pid (id::lfoRate),  "LFO Rate",  skewed (0.01f, 10.0f, 0.5f), 0.25f,
                                               Attr().withStringFromValueFunction ([] (float v, int) { return String (v, 2) + " Hz"; })));
        p.push_back (std::make_unique<Bool>   (pid (id::lfoSync),  "LFO Sync",  false));
        p.push_back (std::make_unique<Choice> (pid (id::lfoNote),  "LFO Note",  lfoNoteNames, 2));
        p.push_back (std::make_unique<Choice> (pid (id::lfoShape), "LFO Shape", lfoShapeNames, 0));
        p.push_back (std::make_unique<Float>  (pid (id::modSize),  "Mod Size",      NormalisableRange<float> (0.0f, 1.0f), 0.0f, pct));
        p.push_back (std::make_unique<Float>  (pid (id::modDiff),  "Mod Diffusion", NormalisableRange<float> (0.0f, 1.0f), 0.0f, pct));
        p.push_back (std::make_unique<Float>  (pid (id::modSpec),  "Mod Spectrum",  NormalisableRange<float> (0.0f, 1.0f), 0.0f, pct));

        p.push_back (std::make_unique<Bool>   (pid (id::freeze),     "Freeze",           false));
        p.push_back (std::make_unique<Bool>   (pid (id::shimmerOn),  "Shimmer On",       false));
        p.push_back (std::make_unique<Float>  (pid (id::shimmer),    "Shimmer",          NormalisableRange<float> (0.0f, 1.0f), 0.35f, pct));
        p.push_back (std::make_unique<Choice> (pid (id::shimmerInt), "Shimmer Interval", intervalNames, 0));
        p.push_back (std::make_unique<Bool>   (pid (id::crushOn),    "Crush On",         false));
        p.push_back (std::make_unique<Float>  (pid (id::crush),      "Crush",            NormalisableRange<float> (0.0f, 1.0f), 0.4f, pct));
        p.push_back (std::make_unique<Bool>   (pid (id::reverseOn),  "Reverse On",       false));
        p.push_back (std::make_unique<Float>  (pid (id::reverse),    "Reverse Length",   skewed (0.1f, 4.0f, 1.0f), 1.0f, sec));
        p.push_back (std::make_unique<Bool>   (pid (id::infinity),   "Infinity",         false));
        p.push_back (std::make_unique<Bool>   (pid (id::bypass),     "Bypass",           false));

        return { p.begin(), p.end() };
    }
}
