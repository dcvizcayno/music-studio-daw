# ms_dsp: built-in effects and metering. Pure C++20, no JUCE, real-time safe after prepare().
add_library(ms_dsp STATIC src/ChannelStrip.cpp src/OutputGuard.cpp src/Effects.cpp src/Interpolation.cpp src/Loudness.cpp src/MrToneEq.cpp src/MrToneShaper.cpp src/MrPoorManTec.cpp src/MrSolidEq.cpp src/MrTape.cpp src/PitchDetector.cpp src/VocalPitchEditor.cpp src/VocalRider.cpp src/SpectralRepair.cpp src/DeReverb.cpp src/MouthRepair.cpp src/MrSpectralDelay.cpp src/MrGranular.cpp src/PluckedString.cpp src/MrTuner.cpp src/MrUtility.cpp src/MrGlue.cpp src/MrMultiComp.cpp src/MrDoubler.cpp src/MrAutoPitch.cpp src/MrDenoise.cpp src/MrFlanger.cpp src/MrTremolo.cpp src/MrAmp.cpp src/StudioEq.cpp src/StudioEqPresets.cpp src/Dynamics.cpp src/BuiltInPresets.cpp src/Space.cpp src/Spectrum.cpp src/SingleCycleScope.cpp src/AudioLog.cpp src/TempoDetect.cpp)
target_include_directories(ms_dsp PUBLIC include)
set_target_properties(ms_dsp PROPERTIES POSITION_INDEPENDENT_CODE TRUE)
ms_enable_warnings(ms_dsp)
