#pragma once

// =============================================================================
// tcxMidiConstants.h - MIDI status types and helpers
// =============================================================================

#include <cstdint>
#include <string>

#if defined(__EMSCRIPTEN__)
  #include <emscripten.h>
#endif

namespace tcx::midi {

using namespace trussc;

// ---------------------------------------------------------------------------
// midiReady() - is the MIDI backend ready to enumerate/open ports?
// ---------------------------------------------------------------------------
// Native backends are ready immediately. On the Web (Emscripten) build, Web
// MIDI is asynchronous: navigator.requestMIDIAccess() resolves a frame or more
// after launch, and touching libremidi before then crashes. Call this each
// frame and only enumerate / open ports once it returns true:
//
//     if (!started_ && midiReady()) { started_ = true; midiIn.openPort(0); }
//
// Note: on the web the access is requested WITHOUT sysex, so sysex send/receive
// (e.g. Launchpad Programmer mode) is native-only. WebMIDI also needs a
// Chromium-based browser served over https.
inline bool midiReady() {
#if defined(__EMSCRIPTEN__)
    return EM_ASM_INT({
        if (typeof globalThis.__libreMidi_access === 'undefined') {
            // Kick the async request off once (matches libremidi's own global).
            if (navigator.requestMIDIAccess && !globalThis.__tcxMidiRequested) {
                globalThis.__tcxMidiRequested = true;
                navigator.requestMIDIAccess().then(
                    function(a) { globalThis.__libreMidi_access = a; },
                    function()  { console.log('tcxMidi: WebMIDI unavailable or denied'); });
            }
            return 0;
        }
        return 1;
    });
#else
    return true;
#endif
}

// ---------------------------------------------------------------------------
// DeviceInfo - one entry from midi::MidiIn::listDevices() / midi::MidiOut::listDevices()
// Mirrors the TrussC convention of AudioDeviceInfo / VideoDeviceInfo.
// ---------------------------------------------------------------------------
struct DeviceInfo {
    int         portNumber = -1;  // pass to openPort(int)
    std::string name;             // display name; pass to openPort(string)

    int                getPortNumber() const { return portNumber; }
    const std::string& getName()       const { return name; }
};

// MIDI message status (high nibble of the status byte for channel messages,
// full byte for system messages). Mirrors libremidi::message_type but kept
// as a TrussC-side enum so user code never needs to touch libremidi headers.
enum class Status : uint8_t {
    Unknown        = 0x00,

    // Channel voice messages (low nibble = channel)
    NoteOff        = 0x80,
    NoteOn         = 0x90,
    PolyAftertouch = 0xA0,  // polyphonic key pressure
    ControlChange  = 0xB0,
    ProgramChange  = 0xC0,
    Aftertouch     = 0xD0,  // channel pressure
    PitchBend      = 0xE0,

    // System common messages
    Sysex          = 0xF0,  // system exclusive start (0xF0 ... 0xF7)
    TimeCode       = 0xF1,  // MTC quarter frame
    SongPosPointer = 0xF2,  // song position pointer (14-bit, in MIDI beats)
    SongSelect     = 0xF3,
    TuneRequest    = 0xF6,
    SysexEnd       = 0xF7,  // end of exclusive

    // System real-time messages
    TimeClock      = 0xF8,  // timing clock (24 per quarter note)
    Start          = 0xFA,
    Continue       = 0xFB,
    Stop           = 0xFC,
    ActiveSensing  = 0xFE,
    SystemReset    = 0xFF,
};

// 14-bit pitch bend center value (no bend).
constexpr int MIDI_PITCH_BEND_CENTER = 8192;

// Human-readable name for a status, handy for logging / monitors.
inline const char* toString(Status s) {
    switch (s) {
        case Status::NoteOff:        return "NoteOff";
        case Status::NoteOn:         return "NoteOn";
        case Status::PolyAftertouch: return "PolyAftertouch";
        case Status::ControlChange:  return "ControlChange";
        case Status::ProgramChange:  return "ProgramChange";
        case Status::Aftertouch:     return "Aftertouch";
        case Status::PitchBend:      return "PitchBend";
        case Status::Sysex:          return "Sysex";
        case Status::TimeCode:       return "TimeCode";
        case Status::SongPosPointer: return "SongPosPointer";
        case Status::SongSelect:     return "SongSelect";
        case Status::TuneRequest:    return "TuneRequest";
        case Status::SysexEnd:       return "SysexEnd";
        case Status::TimeClock:      return "TimeClock";
        case Status::Start:          return "Start";
        case Status::Continue:       return "Continue";
        case Status::Stop:           return "Stop";
        case Status::ActiveSensing:  return "ActiveSensing";
        case Status::SystemReset:    return "SystemReset";
        default:                         return "Unknown";
    }
}

}  // namespace tcx::midi





// Compatibility names are removed in v1.0.0.
namespace tcx { [[deprecated("Use tcx::midi::midiReady. Will be removed in v1.0.0")]] inline bool midiReady() { return tcx::midi::midiReady(); } }
namespace tcx { using MidiDeviceInfo [[deprecated("Use tcx::midi::DeviceInfo. Will be removed in v1.0.0")]] = tcx::midi::DeviceInfo; }
namespace tcx { using MidiStatus [[deprecated("Use tcx::midi::Status. Will be removed in v1.0.0")]] = tcx::midi::Status; }
namespace tcx { [[deprecated("Use tcx::midi::MIDI_PITCH_BEND_CENTER. Will be removed in v1.0.0")]] inline constexpr auto MIDI_PITCH_BEND_CENTER = tcx::midi::MIDI_PITCH_BEND_CENTER; }
namespace tcx { template<class = void> [[deprecated("Use tcx::midi::toString. Will be removed in v1.0.0")]] inline const char* toString(midi::Status value) { return tcx::midi::toString(value); } }

namespace tcx::midi {
using MidiDeviceInfo [[deprecated("Use tcx::midi::DeviceInfo. Will be removed in v1.0.0")]] = DeviceInfo;
}

namespace tcx::midi {
using MidiStatus [[deprecated("Use tcx::midi::Status. Will be removed in v1.0.0")]] = Status;
}
