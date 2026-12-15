#include "preset_builder/services/track_analyzer.hpp"

#include "mastertweak/analysis.hpp"
#include "mastertweak/codec_correction.hpp"

namespace pb {

TrackAnalysis analyseAudio(const mt::AudioFile& audio) {
    const auto snap = mt::analyseFile(audio);

    TrackAnalysis a;
    for (size_t i = 0; i < 7; ++i) {
        a.bandRmsDb[i]       = snap.bands[i].avgRmsDb;
        a.bandCorr[i]        = snap.bands[i].correlation;
        a.bandTransientDb[i] = snap.bands[i].crestDb;
        a.bandWidthDb[i]     = snap.bands[i].widthDb;
    }
    a.overallRmsDb   = snap.overallAvgDb;
    a.overallCorr    = snap.overallCorr;
    a.lra            = snap.lraLu;
    a.integratedLufs = snap.integratedLufs;
    a.plrDb          = snap.plrDb;
    a.truePeakDbtp   = snap.truePeakDbtp;

    if (audio.sourceFormat == mt::SourceFormat::mp3 ||
        audio.sourceFormat == mt::SourceFormat::ogg) {
        const auto corr = mt::computeCodecCorrection(audio);
        for (size_t j = 0; j < 7; ++j) a.bandRmsDb[j] += corr[j];
    }
    return a;
}

double durationSeconds(const mt::AudioFile& audio) {
    return audio.sampleRate > 0
        ? static_cast<double>(audio.numFrames) / audio.sampleRate : 0.0;
}

} // namespace pb
