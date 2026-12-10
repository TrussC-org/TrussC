#include "../../../../core/tests/common/tcTestFailure.h"
// =============================================================================
// tcxHap tests — PCM audio byte order (#419), sample table checks (#343),
// PCM tables, sound descriptions and playback clock (#291)
//
// Four HAP movies with the same -6 dB 440 Hz sine in different PCM formats
// (bin/data, made with ffmpeg, see README.md) are parsed with MovParser and
// decoded with loadPcmTrack(), the path tcx::hap::Player uses:
// - 'sowt' (16-bit little-endian) is the reference;
// - 'twos' (16-bit big-endian) matches it exactly;
// - 'fl32' with 'enda' = 0 (big-endian) and 'fl32' with 'enda' = 1
//   (little-endian) match it within 1/32768;
// - 'fl32' with the 'enda' atom removed is big-endian (the QuickTime default)
//   and matches too;
// - 'fl32' with 'enda' = 1 inside a 'wave' nested in 'wave' is read as
//   big-endian ('wave' is read one level deep) and matches too.
// Sample table checks (#343) parse copies of sine_sowt.mov with changed table
// counts, sizes and atom sizes, and a copy cut inside 'mdat', all made at run
// time in the temp folder.
// PCM tables and sound descriptions (#291) use audio-only movies built in
// memory: constant-size PCM stored per chunk, v0 / v1 / v2 descriptions
// ('lpcm' flags, 16.16 and float64 rates, stsz size 1), formats that are not
// supported. The playback clock (#291) is checked through
// stepPlaybackClock().
// Headless: no window, no GPU, no audio device.
// =============================================================================

#include <TrussC.h>
#include "../../../../core/tests/common/tcDisplayTest.h"
#include "tcxHapPlayer.h"

#include <type_traits>
#include <algorithm>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <initializer_list>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

using namespace std;
using namespace tc;
using namespace tcx::hap;

static int g_fail = 0;
static void check(const string& name, bool ok, const string& detail = "") {
    printf("%-72s %s%s\n", name.c_str(), ok ? "PASS" : "FAIL",
           ok || detail.empty() ? "" : ("  -- " + detail).c_str());
    fflush(stdout);
    if (!ok) ++g_fail;
}

struct Decoded {
    bool ok = false;
    uint32_t fourcc = 0;
    bool bigEndian = false;
    bool floatPcm = false;
    SoundBuffer buffer;
};

static Decoded decode(const fs::path& path) {
    Decoded d;
    MovParser parser;
    if (!parser.open(path)) return d;
    const MovTrack* track = parser.getInfo().getAudioTrack();
    if (!track) return d;
    d.fourcc = track->codecFourCC;
    d.bigEndian = track->isBigEndianPcm();
    d.floatPcm = track->isFloatPcm();
    d.ok = loadPcmTrack(parser, *track, d.buffer);
    return d;
}

// Largest absolute difference to the reference, or -1 when the shapes differ
static double maxDiff(const SoundBuffer& a, const SoundBuffer& ref) {
    if (a.channels != ref.channels || a.sampleRate != ref.sampleRate ||
        a.numSamples != ref.numSamples || a.samples.size() != ref.samples.size()) {
        return -1.0;
    }
    double m = 0.0;
    for (size_t i = 0; i < a.samples.size(); i++) {
        m = max(m, (double)fabs(a.samples[i] - ref.samples[i]));
    }
    return m;
}

static void peakRms(const SoundBuffer& b, double& peak, double& rms) {
    peak = 0.0;
    double sum = 0.0;
    for (float s : b.samples) {
        peak = max(peak, (double)fabs(s));
        sum += (double)s * s;
    }
    rms = b.samples.empty() ? 0.0 : sqrt(sum / b.samples.size());
}

// Copy of a movie whose 'enda' atoms are renamed to an unknown type, so the
// sound description has no 'enda' at all
static bool writeWithoutEnda(const fs::path& src, const fs::path& dst, int& renamed) {
    ifstream in(src, ios::binary);
    if (!in) return false;
    vector<char> bytes((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());
    renamed = 0;
    for (size_t i = 4; i + 4 <= bytes.size(); i++) {
        if (memcmp(&bytes[i], "enda", 4) == 0) {
            memcpy(&bytes[i], "xnda", 4);
            renamed++;
        }
    }
    ofstream out(dst, ios::binary);
    out.write(bytes.data(), (streamsize)bytes.size());
    return (bool)out;
}

static uint32_t getU32(const vector<char>& b, size_t pos) {
    return (uint32_t(uint8_t(b[pos])) << 24) | (uint32_t(uint8_t(b[pos + 1])) << 16) |
           (uint32_t(uint8_t(b[pos + 2])) << 8) | uint32_t(uint8_t(b[pos + 3]));
}

static void putU32(vector<char>& b, size_t pos, uint32_t v) {
    b[pos] = char(v >> 24); b[pos + 1] = char(v >> 16);
    b[pos + 2] = char(v >> 8); b[pos + 3] = char(v);
}

// Copy of a movie whose sound description holds its 'enda' atom inside a
// 'wave' nested in the 'wave' extension, with the value set to 1
// (little-endian). Only the first 'enda' is moved; the sizes of every atom
// that contains it grow by the 8-byte header of the new 'wave'. The movie
// must keep 'moov' after 'mdat', so no chunk offset changes.
static bool writeWithNestedWaveEnda(const fs::path& src, const fs::path& dst) {
    ifstream in(src, ios::binary);
    if (!in) return false;
    vector<char> bytes((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());

    size_t enda = 0;
    for (size_t i = 4; i + 6 <= bytes.size(); i++) {
        if (memcmp(&bytes[i], "enda", 4) == 0) { enda = i - 4; break; }
    }
    if (enda == 0 || getU32(bytes, enda) != 10) return false;

    // Size fields of the atoms that contain 'enda', outermost first
    vector<size_t> parents;
    size_t pos = 0, end = bytes.size();
    bool found = true;
    while (found) {
        found = false;
        while (pos + 8 <= end) {
            const uint32_t size = getU32(bytes, pos);
            if (size < 8 || pos + size > end) return false;
            if (pos < enda && enda < pos + size) {
                const string type(&bytes[pos + 4], 4);
                size_t child = 0;
                if (type == "moov" || type == "trak" || type == "mdia" ||
                    type == "minf" || type == "stbl" || type == "wave") child = pos + 8;
                else if (type == "stsd") child = pos + 16;
                else if (type == "fl32") {
                    // Sound description: extensions follow the fields of its version
                    const int version = (uint8_t(bytes[pos + 16]) << 8) | uint8_t(bytes[pos + 17]);
                    child = pos + (version == 1 ? 52 : version == 2 ? 72 : 36);
                }
                if (child == 0) return false;
                parents.push_back(pos);
                end = pos + size;
                pos = child;
                found = true;
                break;
            }
            pos += size;
        }
    }
    if (parents.empty() || string(&bytes[parents.back() + 4], 4) != "wave") return false;

    for (size_t p : parents) putU32(bytes, p, getU32(bytes, p) + 8);
    const char inner[8] = {0, 0, 0, 18, 'w', 'a', 'v', 'e'};
    bytes.insert(bytes.begin() + enda, inner, inner + 8);
    bytes[enda + 8 + 9] = 1;  // inner 'enda' value: little-endian

    ofstream out(dst, ios::binary);
    out.write(bytes.data(), (streamsize)bytes.size());
    return (bool)out;
}

// -----------------------------------------------------------------------------
// Sample table checks (#343)
// -----------------------------------------------------------------------------

static vector<char> readBytes(const fs::path& path) {
    ifstream in(path, ios::binary);
    if (!in) return {};
    return vector<char>((istreambuf_iterator<char>(in)), istreambuf_iterator<char>());
}

static bool writeBytes(const fs::path& path, const vector<char>& bytes) {
    ofstream out(path, ios::binary);
    out.write(bytes.data(), (streamsize)bytes.size());
    return (bool)out;
}

static bool isType(const vector<char>& b, size_t pos, const char* type) {
    return memcmp(&b[pos + 4], type, 4) == 0;
}

// Offset of the first child atom of the given type in [pos, end), or 0
static size_t findChild(const vector<char>& b, size_t pos, size_t end, const char* type) {
    while (pos + 8 <= end) {
        const uint32_t size = getU32(b, pos);
        if (size < 8 || pos + size > end) return 0;
        if (isType(b, pos, type)) return pos;
        pos += size;
    }
    return 0;
}

// Offset of the 'trak' whose 'hdlr' has the given handler type, or 0
static size_t findTrak(const vector<char>& b, const char* handler) {
    const size_t moov = findChild(b, 0, b.size(), "moov");
    if (!moov) return 0;
    const size_t moovEnd = moov + getU32(b, moov);
    size_t pos = moov + 8;
    while (pos + 8 <= moovEnd) {
        const uint32_t size = getU32(b, pos);
        if (size < 8 || pos + size > moovEnd) return 0;
        if (isType(b, pos, "trak")) {
            const size_t mdia = findChild(b, pos + 8, pos + size, "mdia");
            const size_t hdlr = mdia ? findChild(b, mdia + 8, mdia + getU32(b, mdia), "hdlr") : 0;
            if (hdlr && memcmp(&b[hdlr + 16], handler, 4) == 0) return pos;
        }
        pos += size;
    }
    return 0;
}

// Offset of a table atom ('stsz', 'stts', ...) in the 'stbl' of a track, or 0
static size_t findTable(const vector<char>& b, const char* handler, const char* type) {
    size_t pos = findTrak(b, handler);
    for (const char* t : {"mdia", "minf", "stbl"}) {
        if (!pos) return 0;
        pos = findChild(b, pos + 8, pos + getU32(b, pos), t);
    }
    return pos ? findChild(b, pos + 8, pos + getU32(b, pos), type) : 0;
}

// Copy of a movie whose constant-size video 'stsz' is written as a
// variable-size table with the same size for every sample. The atoms that
// contain it grow by 4 bytes per sample. 'moov' must come after 'mdat', so
// no chunk offset changes. Returns an empty vector when that layout is not
// found.
static vector<char> withVariableVideoStsz(const vector<char>& src) {
    vector<char> b = src;
    const size_t moov = findChild(b, 0, b.size(), "moov");
    const size_t mdat = findChild(b, 0, b.size(), "mdat");
    const size_t trak = findTrak(b, "vide");
    if (!moov || !mdat || moov < mdat || !trak) return {};
    vector<size_t> parents = {moov, trak};
    size_t pos = trak;
    for (const char* t : {"mdia", "minf", "stbl"}) {
        pos = findChild(b, pos + 8, pos + getU32(b, pos), t);
        if (!pos) return {};
        parents.push_back(pos);
    }
    const size_t stsz = findChild(b, pos + 8, pos + getU32(b, pos), "stsz");
    if (!stsz || getU32(b, stsz) != 20) return {};
    const uint32_t size = getU32(b, stsz + 12);
    const uint32_t count = getU32(b, stsz + 16);
    if (size == 0 || count == 0 || count > 1000) return {};

    const uint32_t grow = 4 * count;
    for (size_t p : parents) putU32(b, p, getU32(b, p) + grow);
    putU32(b, stsz, 20 + grow);
    putU32(b, stsz + 12, 0);
    vector<char> entries(grow);
    for (uint32_t i = 0; i < count; i++) putU32(entries, 4 * i, size);
    b.insert(b.begin() + stsz + 20, entries.begin(), entries.end());
    return b;
}

// Copy of a movie with 'moov' moved in front of 'mdat' (the 'stco' chunk
// offsets shifted by the size of 'moov'), cut off cutInMdat bytes into the
// 'mdat' payload
static bool writeMoovFirstTruncated(const vector<char>& src, const fs::path& dst,
                                    size_t cutInMdat) {
    vector<char> b = src;
    const size_t mdat = findChild(b, 0, b.size(), "mdat");
    const size_t moov = findChild(b, 0, b.size(), "moov");
    if (!mdat || !moov || moov < mdat || moov + getU32(b, moov) != b.size()) return false;
    const uint32_t moovSize = getU32(b, moov);
    for (const char* handler : {"vide", "soun"}) {
        const size_t stco = findTable(b, handler, "stco");
        if (!stco) return false;
        const uint32_t count = getU32(b, stco + 12);
        for (uint32_t i = 0; i < count; i++) {
            const size_t at = stco + 16 + 4 * i;
            putU32(b, at, getU32(b, at) + moovSize);
        }
    }
    vector<char> out(b.begin(), b.begin() + mdat);
    out.insert(out.end(), b.begin() + moov, b.end());
    const size_t keep = min(moov - mdat, 8 + cutInMdat);
    out.insert(out.end(), b.begin() + mdat, b.begin() + mdat + keep);
    return writeBytes(dst, out);
}

struct Parsed {
    bool opened = false;
    bool hasVideo = false, hasAudio = false;
    size_t videoSamples = 0;
    uint64_t audioFrames = 0;
};

static Parsed parseFile(const fs::path& path) {
    Parsed r;
    MovParser parser;
    r.opened = parser.open(path);
    if (const MovTrack* v = parser.getInfo().getVideoTrack()) {
        r.hasVideo = true;
        r.videoSamples = v->samples.size();
    }
    if (const MovTrack* a = parser.getInfo().getAudioTrack()) {
        r.hasAudio = true;
        r.audioFrames = a->pcmChunked ? a->pcmFrameCount : a->samples.size();
    }
    return r;
}

static string describe(const Parsed& p) {
    return string(p.opened ? "opened" : "not opened") + ", video " +
           (p.hasVideo ? to_string(p.videoSamples) : string("none")) + ", audio " +
           (p.hasAudio ? to_string(p.audioFrames) : string("none"));
}

static void sampleTableTests(const fs::path& data) {
    const vector<char> orig = readBytes(data / "sine_sowt.mov");
    check("tables: sine_sowt.mov read", !orig.empty());
    if (orig.empty()) return;

    // Video track: 5 HAP frames of 115 bytes; audio track: 24000 PCM frames
    // of 2 bytes. Both 'stsz' tables are constant-size.
    const Parsed valid = parseFile(data / "sine_sowt.mov");
    check("tables: valid file has 5 video samples and 24000 audio frames",
          valid.opened && valid.videoSamples == 5 && valid.audioFrames == 24000, describe(valid));

    MovParser ref;
    ref.open(data / "sine_sowt.mov");
    const MovTrack* refVideo = ref.getInfo().getVideoTrack();

    const size_t videoStts = findTable(orig, "vide", "stts");
    const size_t audioStsz = findTable(orig, "soun", "stsz");
    const size_t mdat = findChild(orig, 0, orig.size(), "mdat");
    check("tables: atoms found in sine_sowt.mov",
          refVideo && mdat && videoStts && audioStsz && getU32(orig, audioStsz + 12) == 2);
    if (!refVideo || !mdat || !videoStts || !audioStsz) return;

    const fs::path tmp = fs::temp_directory_path() / "tcxHap_sample_tables.mov";

    // Copy with the video 'stsz' written as a variable-size table (one entry
    // per frame, same sizes); it parses to the same video samples
    const vector<char> var = withVariableVideoStsz(orig);
    const size_t videoStsz = var.empty() ? 0 : findTable(var, "vide", "stsz");
    bool varSame = false;
    if (videoStsz && writeBytes(tmp, var)) {
        MovParser parser;
        parser.open(tmp);
        const MovTrack* v = parser.getInfo().getVideoTrack();
        varSame = v && v->samples.size() == refVideo->samples.size();
        for (size_t i = 0; varSame && i < v->samples.size(); i++) {
            varSame = v->samples[i].offset == refVideo->samples[i].offset &&
                      v->samples[i].size == refVideo->samples[i].size;
        }
    }
    check("tables: variable-size video stsz copy parses to the same samples", varSame);
    if (!varSame) return;

    // Video 'stsz' entry count larger than the atom: the video track is skipped
    {
        vector<char> b = var;
        putU32(b, videoStsz + 16, 0xFFFFFFF0u);
        writeBytes(tmp, b);
        const Parsed p = parseFile(tmp);
        check("tables: video stsz count 0xFFFFFFF0 -> no video track, audio kept",
              !p.hasVideo && p.hasAudio && p.audioFrames == 24000,
              describe(p));
    }

    // Video 'stts' entry count larger than the atom: 'stts' is ignored and
    // the video track is unchanged
    {
        vector<char> b = orig;
        putU32(b, videoStts + 12, 0xFFFFFFF0u);
        writeBytes(tmp, b);
        MovParser parser;
        parser.open(tmp);
        const MovTrack* v = parser.getInfo().getVideoTrack();
        bool same = v && v->samples.size() == refVideo->samples.size();
        for (size_t i = 0; same && i < v->samples.size(); i++) {
            same = v->samples[i].offset == refVideo->samples[i].offset &&
                   v->samples[i].size == refVideo->samples[i].size &&
                   v->samples[i].timestamp == refVideo->samples[i].timestamp;
        }
        check("tables: video stts count 0xFFFFFFF0 -> video track unchanged",
              same);
    }

    // Audio constant-size 'stsz' with a count of 0xFFFFFFF0: the frame count
    // is what 'stsc' / 'stco' place (24000)
    {
        vector<char> b = orig;
        putU32(b, audioStsz + 16, 0xFFFFFFF0u);
        writeBytes(tmp, b);
        const Parsed p = parseFile(tmp);
        check("tables: audio constant stsz count 0xFFFFFFF0 -> 24000 audio frames",
              p.videoSamples == 5 && p.audioFrames == 24000, describe(p));
    }

    // Constant-size 'stsz' with a count of 0xFFFFFFF0, every 'stsc' entry
    // with 0xFFFFFFF0 samples per chunk, and the first chunk past the end of
    // the file: the sample count is the 'stts' total (24000)
    {
        vector<char> b = orig;
        putU32(b, audioStsz + 16, 0xFFFFFFF0u);
        const size_t stsc = findTable(b, "soun", "stsc");
        const size_t stco = findTable(b, "soun", "stco");
        const bool patched = stsc && stco && getU32(b, stsc + 12) > 0 && getU32(b, stco + 12) > 0;
        if (patched) {
            const uint32_t entries = getU32(b, stsc + 12);
            for (uint32_t i = 0; i < entries; i++) putU32(b, stsc + 16 + 12 * i + 4, 0xFFFFFFF0u);
            putU32(b, stco + 16, uint32_t(b.size() + 4096));
        }
        writeBytes(tmp, b);
        const Parsed p = parseFile(tmp);
        check("tables: constant stsz + stsc 0xFFFFFFF0 per chunk, chunk past the end -> stts total (24000)",
              patched && p.audioFrames == 24000, describe(p));
    }

    // A child atom larger than its parent: the video track's 'mdia' size
    // made larger than its 'trak'. open() returns and skips the video track.
    {
        vector<char> b = orig;
        const size_t trak = findTrak(b, "vide");
        const size_t mdia = trak ? findChild(b, trak + 8, trak + getU32(b, trak), "mdia") : 0;
        if (mdia) putU32(b, mdia, getU32(b, mdia) + 0x10000);
        writeBytes(tmp, b);
        const Parsed p = parseFile(tmp);
        check("tables: child atom larger than its parent -> video track skipped",
              mdia && !p.hasVideo && p.hasAudio, describe(p));
    }

    // One variable 'stsz' entry of 0xFFFFFFF0: that sample lies past the end
    // of the file, so readSample() returns false without sizing the buffer
    {
        vector<char> b = var;
        putU32(b, videoStsz + 20 + 4 * 2, 0xFFFFFFF0u);
        writeBytes(tmp, b);
        MovParser parser;
        const bool opened = parser.open(tmp);
        const MovTrack* v = parser.getInfo().getVideoTrack();
        check("tables: stsz entry 0xFFFFFFF0 -> video track kept with 5 samples",
              opened && v && v->samples.size() == 5);
        if (v && v->samples.size() == 5) {
            vector<uint8_t> buf;
            const bool read = parser.readSample(*v, 2, buf);
            check("tables: stsz entry 0xFFFFFFF0 -> readSample() false, buffer not sized",
                  !read && buf.capacity() == 0, "capacity " + to_string(buf.capacity()));
            check("tables: stsz entry 0xFFFFFFF0 -> next sample reads",
                  parser.readSample(*v, 3, buf) && buf.size() == v->samples[3].size);
        }
    }

    // 'moov' in front of 'mdat', file cut inside 'mdat' where the third video
    // frame starts: the sample counts are unchanged, a sample past the cut
    // fails to read, and earlier samples still read after that
    {
        const size_t cut = (size_t)(refVideo->samples[2].offset - (mdat + 8));
        const bool written = writeMoovFirstTruncated(orig, tmp, cut);
        check("tables: moov-first copy cut inside mdat written", written);
        if (written) {
            MovParser parser;
            const bool opened = parser.open(tmp);
            const MovTrack* v = parser.getInfo().getVideoTrack();
            const MovTrack* a = parser.getInfo().getAudioTrack();
            check("tables: cut file -> counts unchanged (5 video samples, 24000 audio frames)",
                  opened && v && a && v->samples.size() == 5 && a->pcmFrameCount == 24000);
            if (v && v->samples.size() == 5) {
                vector<uint8_t> buf;
                const bool last = parser.readSample(*v, 4, buf);
                const bool first = parser.readSample(*v, 0, buf);
                const bool firstSize = buf.size() == v->samples[0].size;
                check("tables: cut file -> sample past the cut fails, then sample 0 reads",
                      !last && first && firstSize);
                check("tables: cut file -> sample 1 reads too",
                      parser.readSample(*v, 1, buf) && buf.size() == v->samples[1].size);
            }
        }
    }

    error_code ec;
    fs::remove(tmp, ec);
}

// -----------------------------------------------------------------------------
// PCM sample tables and sound descriptions (#291)
// -----------------------------------------------------------------------------
// Audio-only movies are built in memory (ftyp, mdat, moov/trak/mdia/minf/stbl)
// and written to the temp folder.

static void appendU16(vector<char>& b, uint32_t v) {
    b.push_back(char(v >> 8)); b.push_back(char(v));
}
static void appendU32(vector<char>& b, uint32_t v) {
    b.push_back(char(v >> 24)); b.push_back(char(v >> 16));
    b.push_back(char(v >> 8)); b.push_back(char(v));
}
static void appendU64(vector<char>& b, uint64_t v) {
    appendU32(b, uint32_t(v >> 32)); appendU32(b, uint32_t(v));
}
static vector<char> makeAtom(const char* type, const vector<char>& payload) {
    vector<char> b;
    appendU32(b, uint32_t(8 + payload.size()));
    b.insert(b.end(), type, type + 4);
    b.insert(b.end(), payload.begin(), payload.end());
    return b;
}
static vector<char> concat(initializer_list<vector<char>> parts) {
    vector<char> b;
    for (const auto& p : parts) b.insert(b.end(), p.begin(), p.end());
    return b;
}

struct SoundDesc {
    const char* fourcc = "sowt";
    int version = 0;            // 0, 1 or 2
    uint32_t channels = 2;
    uint32_t bits = 16;
    double rate = 48000.0;
    uint32_t lpcmFlags = 0;     // v2 formatSpecificFlags
    uint32_t packetPadding = 0; // extra bytes per packet (unsupported)
};

struct PcmMovie {
    SoundDesc desc;
    uint32_t stszSize = 4;      // constant 'stsz' size
    uint32_t frames = 0;        // 'stsz' count (one sample per frame)
    uint32_t framesPerChunk = 0;
    vector<char> audio;         // mdat payload; zero-filled when empty
};

static vector<char> soundDescription(const SoundDesc& d) {
    vector<char> e;
    e.insert(e.end(), 6, 0);           // reserved
    appendU16(e, 1);                   // data reference index
    appendU16(e, d.version);
    appendU16(e, 0);                   // revision
    appendU32(e, 0);                   // vendor
    if (d.version == 2) {
        // The v0 fields hold fixed values in v2
        appendU16(e, 3); appendU16(e, 16); appendU16(e, 0xFFFE); appendU16(e, 0);
        appendU32(e, 0x00010000);
        appendU32(e, 72);              // sizeOfStructOnly
        uint64_t rateBits = 0;
        memcpy(&rateBits, &d.rate, sizeof(rateBits));
        appendU64(e, rateBits);
        appendU32(e, d.channels);
        appendU32(e, 0x7F000000);
        appendU32(e, d.bits);
        appendU32(e, d.lpcmFlags);
        appendU32(e, d.bits / 8 * d.channels + d.packetPadding);  // constBytesPerAudioPacket
        appendU32(e, 1);                        // constLPCMFramesPerAudioPacket
    } else {
        appendU16(e, d.channels); appendU16(e, d.bits); appendU16(e, 0); appendU16(e, 0);
        appendU32(e, uint32_t(d.rate * 65536.0 + 0.5));
        if (d.version == 1) {
            appendU32(e, 1);                        // samplesPerPacket
            appendU32(e, d.bits / 8);               // bytesPerPacket
            appendU32(e, d.bits / 8 * d.channels + d.packetPadding);  // bytesPerFrame
            appendU32(e, 2);                        // legacy bytesPerSample
        }
    }
    vector<char> entry;
    appendU32(entry, uint32_t(8 + e.size()));
    entry.insert(entry.end(), d.fourcc, d.fourcc + 4);
    entry.insert(entry.end(), e.begin(), e.end());
    return entry;
}

// frames must be a multiple of framesPerChunk; the chunks are laid out back
// to back in 'mdat'
static vector<char> buildPcmMovie(const PcmMovie& m, uint64_t audioBytes) {
    const vector<char> ftyp = makeAtom("ftyp", {'q', 't', ' ', ' ', 0, 0, 2, 0, 'q', 't', ' ', ' '});
    const uint64_t mdatStart = ftyp.size() + 8;

    vector<char> stsd; appendU32(stsd, 0); appendU32(stsd, 1);
    const vector<char> sd = soundDescription(m.desc);
    stsd.insert(stsd.end(), sd.begin(), sd.end());
    vector<char> stts; appendU32(stts, 0); appendU32(stts, 1); appendU32(stts, m.frames); appendU32(stts, 1);
    vector<char> stsc; appendU32(stsc, 0); appendU32(stsc, 1);
    appendU32(stsc, 1); appendU32(stsc, m.framesPerChunk); appendU32(stsc, 1);
    vector<char> stsz; appendU32(stsz, 0); appendU32(stsz, m.stszSize); appendU32(stsz, m.frames);
    if (m.stszSize == 0) {
        for (uint32_t i = 0; i < m.frames; i++) appendU32(stsz, m.desc.bits / 8 * m.desc.channels);
    }
    const uint32_t chunks = m.frames / m.framesPerChunk;
    const uint64_t chunkBytes = audioBytes / chunks;
    vector<char> stco; appendU32(stco, 0); appendU32(stco, chunks);
    for (uint32_t i = 0; i < chunks; i++) appendU32(stco, uint32_t(mdatStart + i * chunkBytes));

    const vector<char> stbl = makeAtom("stbl", concat({makeAtom("stsd", stsd), makeAtom("stts", stts),
        makeAtom("stsc", stsc), makeAtom("stsz", stsz), makeAtom("stco", stco)}));
    vector<char> mdhd; appendU32(mdhd, 0); appendU32(mdhd, 0); appendU32(mdhd, 0);
    appendU32(mdhd, uint32_t(m.desc.rate)); appendU32(mdhd, m.frames); appendU32(mdhd, 0);
    vector<char> hdlr; appendU32(hdlr, 0); appendU32(hdlr, 0);
    hdlr.insert(hdlr.end(), {'s', 'o', 'u', 'n'}); hdlr.insert(hdlr.end(), 13, 0);
    const vector<char> moov = makeAtom("moov", makeAtom("trak", makeAtom("mdia",
        concat({makeAtom("mdhd", mdhd), makeAtom("hdlr", hdlr), makeAtom("minf", stbl)}))));

    vector<char> b = ftyp;
    appendU32(b, uint32_t(8 + audioBytes));
    b.insert(b.end(), {'m', 'd', 'a', 't'});
    if (m.audio.empty()) b.resize(b.size() + audioBytes, 0);
    else b.insert(b.end(), m.audio.begin(), m.audio.end());
    b.insert(b.end(), moov.begin(), moov.end());
    return b;
}

// Known 16-bit value of frame i, channel c (bytes of 0x80 and above in both
// positions)
static int16_t patternValue(uint32_t i, uint32_t c) {
    return int16_t(uint16_t(i * 37u + c * 1000u + 0x8001u * (i & 1u)));
}

// Interleaved PCM of the pattern: 16-bit (little- or big-endian) or 32-bit
// float (value / 32768, little- or big-endian)
static vector<char> patternAudio(uint32_t frames, uint32_t channels, bool bigEndian, bool isFloat) {
    vector<char> b;
    for (uint32_t i = 0; i < frames; i++) {
        for (uint32_t c = 0; c < channels; c++) {
            const int16_t v = patternValue(i, c);
            if (isFloat) {
                const float f = v / 32768.0f;
                uint32_t u; memcpy(&u, &f, 4);
                for (int k = 0; k < 4; k++) {
                    const int shift = bigEndian ? 8 * (3 - k) : 8 * k;
                    b.push_back(char(u >> shift));
                }
            } else {
                const uint16_t u = uint16_t(v);
                if (bigEndian) { b.push_back(char(u >> 8)); b.push_back(char(u)); }
                else { b.push_back(char(u)); b.push_back(char(u >> 8)); }
            }
        }
    }
    return b;
}

static bool matchesPattern(const SoundBuffer& buf, uint32_t frames, uint32_t channels) {
    if (buf.numSamples != frames || (uint32_t)buf.channels != channels ||
        buf.samples.size() != (size_t)frames * channels) return false;
    for (uint32_t i = 0; i < frames; i++) {
        for (uint32_t c = 0; c < channels; c++) {
            if (buf.samples[(size_t)i * channels + c] != patternValue(i, c) / 32768.0f) return false;
        }
    }
    return true;
}

struct PcmParsed {
    bool opened = false;
    bool hasAudio = false;
    size_t entries = 0;
    bool chunked = false;
    uint64_t frames = 0;
    uint64_t bytes = 0;
    uint32_t rate = 0;
    uint32_t channels = 0, bits = 0;
    bool bigEndian = false, isFloat = false;
    bool supported = false;
    string why;
    bool decoded = false;
    SoundBuffer buffer;
};

static PcmParsed parsePcm(const fs::path& path, bool decodeIt) {
    PcmParsed r;
    MovParser parser;
    r.opened = parser.open(path);
    const MovTrack* a = parser.getInfo().getAudioTrack();
    if (!a) return r;
    r.hasAudio = true;
    r.entries = a->samples.size();
    r.chunked = a->pcmChunked;
    r.frames = a->pcmFrameCount;
    for (const auto& s : a->samples) r.bytes += s.size;
    r.rate = a->sampleRate;
    r.channels = a->channels;
    r.bits = (uint32_t)a->getPcmBits();
    r.bigEndian = a->isBigEndianPcm();
    r.isFloat = a->isFloatPcm();
    r.supported = a->isPcmFormatSupported(r.why);
    if (decodeIt) {
        r.decoded = loadPcmTrack(parser, *a, r.buffer);
    }
    return r;
}

static string describePcm(const PcmParsed& p) {
    return string(p.opened ? "opened" : "not opened") + ", " + to_string(p.entries) + " entries, " +
           to_string(p.frames) + " frames, " + to_string(p.bytes) + " bytes, " +
           to_string(p.channels) + " ch, " + to_string(p.bits) + " bit, " + to_string(p.rate) +
           " Hz" + (p.bigEndian ? ", BE" : ", LE") + (p.isFloat ? ", float" : "") +
           (p.why.empty() ? "" : ", " + p.why);
}

static void pcmTableTests(const fs::path& data) {
    const fs::path tmp = fs::temp_directory_path() / "tcxHap_pcm_tables.mov";

    // v0 'sowt' fixture: chunk entries, 24000 frames, decodes as before
    {
        const PcmParsed p = parsePcm(data / "sine_sowt.mov", true);
        check("pcm: sine_sowt.mov (v0 sowt) -> 5 chunk entries, 24000 frames, 48000 Hz",
              p.chunked && p.entries == 5 && p.frames == 24000 && p.rate == 48000 &&
              p.channels == 1 && p.bits == 16 && p.decoded && p.buffer.numSamples == 24000,
              describePcm(p));
    }

    // v0 'sowt', 2 ch, 16 bit, 48000 Hz, 60 s: stsz size 4 count 2880000,
    // 48000 frames per chunk, 60 chunks, zero-filled mdat
    {
        PcmMovie m;
        m.frames = 48000 * 60;
        m.framesPerChunk = 48000;
        const bool written = writeBytes(tmp, buildPcmMovie(m, (uint64_t)m.frames * 4));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: 60 s v0 sowt 2 ch -> 60 entries, 2880000 frames",
              written && p.chunked && p.entries == 60 && p.frames == 2880000 &&
              p.bytes == 2880000u * 4, describePcm(p));
        check("pcm: 60 s v0 sowt 2 ch -> decodes all frames as silence",
              p.decoded && p.buffer.numSamples == 2880000 && p.buffer.channels == 2 &&
              p.buffer.sampleRate == 48000 && p.buffer.samples.size() == 2880000u * 2 &&
              all_of(p.buffer.samples.begin(), p.buffer.samples.end(),
                     [](float sample) { return sample == 0.0f; }),
              describePcm(p));
    }

    // v2 'lpcm' at 96000.0 Hz, 2 ch (ffmpeg writes v2 'lpcm' for sample
    // rates above 65535)
    struct V2Case {
        const char* name;
        uint32_t bits;
        uint32_t flags;
        bool bigEndian;
        bool isFloat;
    };
    const uint32_t kPacked = 8;
    const V2Case v2Cases[] = {
        {"lpcm v2 96000 Hz 16-bit LE", 16, LPCM_FLAG_SIGNED_INTEGER | kPacked, false, false},
        {"lpcm v2 96000 Hz 16-bit BE", 16, LPCM_FLAG_SIGNED_INTEGER | LPCM_FLAG_BIG_ENDIAN | kPacked, true, false},
        {"lpcm v2 96000 Hz 32-bit float LE", 32, LPCM_FLAG_FLOAT | kPacked, false, true},
        {"lpcm v2 96000 Hz 32-bit float BE", 32, LPCM_FLAG_FLOAT | LPCM_FLAG_BIG_ENDIAN | kPacked, true, true},
    };
    for (const V2Case& c : v2Cases) {
        PcmMovie m;
        m.desc.fourcc = "lpcm";
        m.desc.version = 2;
        m.desc.rate = 96000.0;
        m.desc.bits = c.bits;
        m.desc.lpcmFlags = c.flags;
        m.stszSize = c.bits / 8 * 2;
        m.frames = 9600;
        m.framesPerChunk = 4800;
        m.audio = patternAudio(m.frames, 2, c.bigEndian, c.isFloat);
        const bool written = writeBytes(tmp, buildPcmMovie(m, m.audio.size()));
        const PcmParsed p = parsePcm(tmp, true);
        const string n = string("pcm: ") + c.name;
        check(n + " -> 96000 Hz, 2 ch, " + to_string(c.bits) + " bit",
              written && p.rate == 96000 && p.channels == 2 && p.bits == c.bits &&
              p.bigEndian == c.bigEndian && p.isFloat == c.isFloat && p.supported,
              describePcm(p));
        check(n + " -> 2 chunk entries, samples match",
              p.chunked && p.entries == 2 && p.decoded && matchesPattern(p.buffer, m.frames, 2),
              describePcm(p));
    }

    // v2 'lpcm' formats SoundBuffer does not decode: reported as not
    // supported, and loadPcmTrack() returns false (tcx::hap::Player then loads
    // without audio)
    const V2Case unsupported[] = {
        {"lpcm v2 24-bit", 24, LPCM_FLAG_SIGNED_INTEGER | kPacked, false, false},
        {"lpcm v2 64-bit float", 64, LPCM_FLAG_FLOAT | kPacked, false, true},
        {"lpcm v2 non-interleaved", 16, LPCM_FLAG_SIGNED_INTEGER | LPCM_FLAG_NON_INTERLEAVED, false, false},
        {"lpcm v2 unsigned 16-bit", 16, kPacked, false, false},
    };
    for (const V2Case& c : unsupported) {
        PcmMovie m;
        m.desc.fourcc = "lpcm";
        m.desc.version = 2;
        m.desc.rate = 96000.0;
        m.desc.bits = c.bits;
        m.desc.lpcmFlags = c.flags;
        m.stszSize = c.bits / 8 * 2;
        m.frames = 960;
        m.framesPerChunk = 480;
        const bool written = writeBytes(tmp, buildPcmMovie(m, (uint64_t)m.frames * m.stszSize));
        const PcmParsed p = parsePcm(tmp, true);
        check(string("pcm: ") + c.name + " -> not supported, loadPcmTrack() false",
              written && p.hasAudio && p.chunked && !p.supported && !p.why.empty() && !p.decoded,
              describePcm(p));
    }

    // v1 'sowt' with stsz size 1: each chunk is framesPerChunk * 4 bytes
    {
        PcmMovie m;
        m.desc.version = 1;
        m.desc.rate = 44100.0;
        m.stszSize = 1;
        m.frames = 44100;
        m.framesPerChunk = 4410;
        m.audio = patternAudio(m.frames, 2, false, false);
        const bool written = writeBytes(tmp, buildPcmMovie(m, m.audio.size()));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: v1 sowt stsz 1 -> PCM byte count is frames * 4",
              written && p.chunked && p.entries == 10 && p.frames == 44100 &&
              p.bytes == 44100u * 4, describePcm(p));
        check("pcm: v1 sowt stsz 1 -> 44100 Hz, samples match",
              p.rate == 44100 && p.decoded && matchesPattern(p.buffer, m.frames, 2), describePcm(p));
    }

    // v1 'twos' with stsz size 1: big-endian, same samples
    {
        PcmMovie m;
        m.desc.fourcc = "twos";
        m.desc.version = 1;
        m.stszSize = 1;
        m.frames = 4800;
        m.framesPerChunk = 1200;
        m.audio = patternAudio(m.frames, 2, true, false);
        const bool written = writeBytes(tmp, buildPcmMovie(m, m.audio.size()));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: v1 twos stsz 1 -> big-endian, samples match",
              written && p.bigEndian && p.entries == 4 && p.bytes == 4800u * 4 && p.decoded &&
              matchesPattern(p.buffer, m.frames, 2), describePcm(p));
    }

    // Variable-size PCM keeps one entry per sample and preserves its data.
    {
        PcmMovie m;
        m.stszSize = 0;
        m.frames = 24;
        m.framesPerChunk = 6;
        m.audio = patternAudio(m.frames, 2, false, false);
        const bool written = writeBytes(tmp, buildPcmMovie(m, m.audio.size()));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: variable-size sowt -> per-sample entries, samples match",
              written && !p.chunked && p.entries == m.frames && p.bytes == m.audio.size() &&
              p.decoded && matchesPattern(p.buffer, m.frames, 2), describePcm(p));
    }

    // Sound descriptions with padded packets cannot use the packed decoder.
    for (int version : {1, 2}) {
        PcmMovie m;
        m.desc.version = version;
        if (version == 2) {
            m.desc.fourcc = "lpcm";
            m.desc.lpcmFlags = LPCM_FLAG_SIGNED_INTEGER;
        }
        m.desc.packetPadding = 4;
        m.frames = 24;
        m.framesPerChunk = 6;
        const bool written = writeBytes(tmp, buildPcmMovie(m, uint64_t(m.frames) * 8));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: v" + to_string(version) + " padded packets -> audio track skipped",
              written && !p.hasAudio && !p.decoded, describePcm(p));
    }

    // Unsupported packet layouts leave the movie's video track available.
    {
        vector<char> b = readBytes(data / "sine_fl32be.mov");
        const size_t stsd = findTable(b, "soun", "stsd");
        const bool patched = stsd && getU32(b, stsd + 16) >= 52;
        if (patched) putU32(b, stsd + 16 + 44, 8); // v1 bytesPerFrame (was 4)
        const bool written = writeBytes(tmp, b);
        const Parsed p = parseFile(tmp);
        check("pcm: unsupported packet layout -> video kept, audio skipped",
              patched && written && p.opened && p.hasVideo && p.videoSamples == 5 &&
              !p.hasAudio, describe(p));
    }

    // A v2 rate that rounds beyond the decoder's int range is unsupported.
    {
        PcmMovie m;
        m.desc.version = 2;
        m.desc.fourcc = "lpcm";
        m.desc.lpcmFlags = LPCM_FLAG_SIGNED_INTEGER | kPacked;
        m.desc.rate = 2147483647.75;
        m.frames = 24;
        m.framesPerChunk = 6;
        const bool written = writeBytes(tmp, buildPcmMovie(m, uint64_t(m.frames) * 4));
        const PcmParsed p = parsePcm(tmp, true);
        check("pcm: v2 rate rounds past int range -> not supported",
              written && p.hasAudio && p.rate == 0 && !p.supported && !p.decoded,
              describePcm(p));
    }

    // v0 rate with a fraction (16.16): rounded to whole Hz
    {
        PcmMovie m;
        m.desc.rate = 22254.5454;
        m.frames = 2000;
        m.framesPerChunk = 1000;
        const bool written = writeBytes(tmp, buildPcmMovie(m, (uint64_t)m.frames * 4));
        const PcmParsed p = parsePcm(tmp, false);
        check("pcm: v0 rate 22254.5454 (16.16) -> 22255 Hz",
              written && p.rate == 22255, describePcm(p));
    }

    error_code ec;
    fs::remove(tmp, ec);
}

// -----------------------------------------------------------------------------
// Playback clock (#291): stepPlaybackClock()
// -----------------------------------------------------------------------------

static void clockTests() {
    const double dt = 1.0 / 60.0;
    const double duration = 10.0;
    const double threshold = 0.5;

    // Audio master, the audio clock 1% faster than the wall clock, the audio
    // position advancing in 512-frame mixer blocks at 48 kHz, a 10 s video
    // looping for 10000 steps: the video stays within the threshold of the
    // audio without a hard re-sync
    auto runDrift = [&](bool irregular, double& maxDiff, int& resyncs, int& wraps) {
        double t = 0.0, audioExact = 0.0;
        maxDiff = 0.0; resyncs = 0; wraps = 0;
        const double block = 512.0 / 48000.0;
        for (int i = 0; i < 10000; i++) {
            // Irregular deltas: alternately 0 and two frames
            const double d = irregular ? ((i & 1) ? 2.0 * dt : 0.0) : dt;
            audioExact += d * 1.01;
            const double audioPos = floor(audioExact / block) * block;
            PlaybackClockInput in;
            in.time = t; in.dt = d; in.speed = 1.0; in.duration = duration; in.loop = true;
            in.audioMaster = true; in.audioTime = audioPos; in.resyncThreshold = threshold;
            const PlaybackClockStep s = stepPlaybackClock(in);
            t = s.time;
            if (s.resynced) resyncs++;
            if (s.wrapped) {
                // tcx::hap::Player moves the audio to the wrapped time
                wraps++;
                audioExact = t;
            } else {
                maxDiff = max(maxDiff, fabs(t - audioPos));
            }
        }
    };
    double maxDiff = 0.0;
    int resyncs = 0, wraps = 0;
    runDrift(false, maxDiff, resyncs, wraps);
    check("clock: audio 1% fast, 10000 steps -> |video - audio| < threshold, no re-sync",
          maxDiff < threshold && resyncs == 0 && wraps >= 16,
          "max " + to_string(maxDiff) + " s, " + to_string(resyncs) + " re-syncs, " +
          to_string(wraps) + " wraps");
    check("clock: audio 1% fast -> |video - audio| stays under 20 ms", maxDiff < 0.02,
          "max " + to_string(maxDiff) + " s");
    runDrift(true, maxDiff, resyncs, wraps);
    check("clock: irregular deltas, 10000 steps -> |video - audio| < threshold, no re-sync",
          maxDiff < threshold && resyncs == 0, "max " + to_string(maxDiff) + " s, " +
          to_string(resyncs) + " re-syncs");

    // A continuous clock 1% faster than wall time converges to a small,
    // stable lag. Check the initial transient and the final 60-step error range.
    {
        PlaybackClockInput in;
        in.dt = dt; in.audioMaster = true;
        double earlyError = 0.0, lateMin = 1.0, lateMax = 0.0;
        bool resynced = false;
        for (int i = 1; i <= 600; ++i) {
            in.audioTime = i * dt * 1.01;
            const PlaybackClockStep step = stepPlaybackClock(in);
            in.time = step.time;
            resynced = resynced || step.resynced;
            const double error = fabs(step.time - in.audioTime);
            if (i == 1) earlyError = error;
            if (i > 540) {
                lateMin = min(lateMin, error);
                lateMax = max(lateMax, error);
            }
        }
        check("clock: audio clock 1% fast -> converges to stable lag below 3 ms",
              !resynced && lateMax < 0.003 && lateMax - lateMin < 1e-9 &&
              earlyError < lateMin * 0.1,
              "lag " + to_string(lateMax) + " s, range " + to_string(lateMax - lateMin));
    }

    // Device-period positions at 48 kHz: supply exact deltas, no real time.
    // Include one buffer of mixed-audio lead. Repeated audio positions must
    // still advance video time every refresh, with increments below 20 ms.
    for (int bufferFrames : {2048, 480}) {
        const double period = bufferFrames / 48000.0;
        PlaybackClockInput in;
        in.dt = dt; in.audioMaster = true;
        double minAdvance = 1.0, maxAdvance = 0.0;
        int repeats = 0, updates = 0;
        bool smooth = true;
        for (int i = 1; i <= 10000; ++i) {
            const double audioPosition = (floor(i * dt / period) + 1.0) * period;
            if (audioPosition == in.audioTime) ++repeats;
            else ++updates;
            in.audioTime = audioPosition;
            const PlaybackClockStep step = stepPlaybackClock(in);
            const double advance = step.time - in.time;
            minAdvance = min(minAdvance, advance);
            maxAdvance = max(maxAdvance, advance);
            smooth = smooth && advance > 0.0 && advance < 0.020 &&
                     !step.resynced && !step.wrapped && !step.ended;
            in.time = step.time;
        }
        check("clock: coarse " + to_string(bufferFrames) +
              "-frame audio positions -> video advances every 60 Hz step below 20 ms",
              smooth && updates > 0 && (bufferFrames != 2048 || repeats > 0),
              "min " + to_string(minAdvance) + " s, max " + to_string(maxAdvance) +
              " s, " + to_string(repeats) + " repeated positions");
    }

    // Hard re-sync: the audio position 2 s ahead of the video
    {
        PlaybackClockInput in;
        in.time = 3.0; in.dt = dt; in.duration = duration; in.loop = true;
        in.audioMaster = true; in.audioTime = 5.0; in.resyncThreshold = threshold;
        const PlaybackClockStep s = stepPlaybackClock(in);
        check("clock: difference above the threshold -> video set to the audio position",
              s.resynced && s.time == 5.0, to_string(s.time));
        in.resyncThreshold = 0.0;
        const PlaybackClockStep s2 = stepPlaybackClock(in);
        check("clock: threshold 0 -> slew without hard re-sync",
              !s2.resynced && s2.time > in.time + in.dt && s2.time < 5.0,
              to_string(s2.time));
        in.resyncThreshold = -1.0;
        const PlaybackClockStep s3 = stepPlaybackClock(in);
        check("clock: negative threshold -> slew without hard re-sync",
              !s3.resynced && s3.time == s2.time);
    }

    // Forward audio at a changed speed still drives the video position.
    {
        PlaybackClockInput in;
        in.time = 2.0; in.dt = 0.25; in.speed = 2.0; in.duration = duration;
        in.audioMaster = true; in.audioTime = 2.5;
        const PlaybackClockStep s = stepPlaybackClock(in);
        check("clock: forward speed 2 -> follows matching audio position",
              s.time == 2.5 && !s.resynced && !s.ended);
        in.audioTime = 1.0;
        const PlaybackClockStep behind = stepPlaybackClock(in);
        check("clock: audio behind above threshold -> video re-syncs backward",
              behind.time == 1.0 && behind.resynced);
    }

    // Synthetic 2-second audio in a 5-second video. Its position remains at
    // 2 after it stops; supplied deltas must carry video on to end or wrap.
    // Model update()'s audio-master selection and syncAudioTo() at the wrap,
    // including restarting stopped audio, without an audio device or sleeps.
    for (bool loop : {false, true}) {
        const bool hasAudio = true;
        bool audioPlaying = true;
        double audioPosition = 2.0;
        int audioRestarts = 0, audioSeeks = 0;
        PlaybackClockInput in;
        in.time = 1.5; in.dt = 0.5; in.duration = 5.0; in.loop = loop;
        auto updateClock = [&]() {
            in.audioMaster = hasAudio && in.speed > 0 && audioPlaying;
            in.audioTime = in.audioMaster ? audioPosition : 0.0;
            const PlaybackClockStep step = stepPlaybackClock(in);
            in.time = step.time;
            if (step.wrapped && hasAudio && in.speed > 0) {
                // Synthetic syncAudioTo(step.time): play if stopped, then seek.
                if (!audioPlaying) {
                    audioPlaying = true;
                    ++audioRestarts;
                }
                audioPosition = step.time;
                ++audioSeeks;
            }
            return step;
        };
        const PlaybackClockStep lastAudioStep = updateClock();
        bool exact = lastAudioStep.time == 2.0 &&
                     !lastAudioStep.wrapped && !lastAudioStep.ended;
        audioPlaying = false;
        PlaybackClockStep step;
        for (int i = 1; i <= 6; ++i) {
            step = updateClock();
            const bool boundary = i == 6;
            const double expected = boundary && loop ? 0.0 : 2.0 + i * 0.5;
            exact = exact && step.time == expected &&
                    step.wrapped == (boundary && loop) &&
                    step.ended == (boundary && !loop);
        }
        if (!loop) {
            check("clock: shorter audio stops -> wall clock reaches video end",
                  exact && step.time == 5.0 && step.ended &&
                  !audioPlaying && audioPosition == 2.0 && audioSeeks == 0);
        } else {
            check("clock: shorter audio stops -> video wraps and restarts/resyncs audio",
                  exact && step.time == 0.0 && step.wrapped &&
                  audioPlaying && audioPosition == 0.0 &&
                  audioRestarts == 1 && audioSeeks == 1);
            in.dt = 0.125;
            audioPosition = 0.25;
            const PlaybackClockStep resumed = updateClock();
            check("clock: shorter audio after wrap -> clock slews toward playing audio again",
                  resumed.time == 0.1875 && !resumed.resynced &&
                  !resumed.wrapped && !resumed.ended &&
                  audioRestarts == 1 && audioSeeks == 1);
        }
    }

    // Wall clock (no audio): dt * speed per step, wraps with fmod
    {
        double t = 0.0;
        int wrapsWall = 0;
        bool exact = true;
        for (int i = 0; i < 1000; i++) {
            PlaybackClockInput in;
            in.time = t; in.dt = 0.25; in.speed = 1.5; in.duration = duration; in.loop = true;
            const PlaybackClockStep s = stepPlaybackClock(in);
            const double expected = fmod(t + 0.375, duration);
            exact = exact && s.time == expected && !s.resynced;
            if (s.wrapped) wrapsWall++;
            t = s.time;
        }
        check("clock: no audio -> time advances by dt * speed and wraps",
              exact && wrapsWall == 37, to_string(wrapsWall) + " wraps");
    }

    // Reverse (speed < 0, wall clock): wraps from the start to the end
    {
        PlaybackClockInput in;
        in.time = 0.1; in.dt = 0.2; in.speed = -1.0; in.duration = duration; in.loop = true;
        const PlaybackClockStep s = stepPlaybackClock(in);
        check("clock: reverse past the start with loop -> wraps to the end",
              s.wrapped && fabs(s.time - 9.9) < 1e-9, to_string(s.time));
        in.loop = false;
        const PlaybackClockStep s2 = stepPlaybackClock(in);
        check("clock: reverse past the start without loop -> ended at 0",
              s2.ended && s2.time == 0.0, to_string(s2.time));
    }

    // Forward past the end without loop: ended
    {
        PlaybackClockInput in;
        in.time = 9.99; in.dt = dt; in.duration = duration; in.loop = false;
        in.audioMaster = true; in.audioTime = 10.0;
        const PlaybackClockStep s = stepPlaybackClock(in);
        check("clock: forward past the end without loop -> ended", s.ended && !s.wrapped);
    }
}

int runVideoTests();
int runChunkTableTests();

// Optional GPU-backed playback failure checks (run under Xvfb on Linux).
class PlaybackErrorApp : public App {
public:
    void draw() override {
        const auto source = getDataPath("sine_sowt.mov");
        auto bytes = readBytes(source);
        MovParser parser;
        bool opened = parser.open(source);
        const auto* track = opened ? parser.getInfo().getVideoTrack() : nullptr;
        check("error fixture has three samples", track && track->samples.size() >= 3);
        if (!track || track->samples.size() < 3) { exitApp(); return; }
        const auto sample = track->samples[2];
        const auto tmp = fs::temp_directory_path() / "tcxHap_playback_error.mov";
        const size_t mdat = findChild(bytes, 0, bytes.size(), "mdat");
        bool written = writeMoovFirstTruncated(bytes, tmp, sample.offset - mdat - 8 + sample.size / 2);
        check("truncated playback fixture written", written);
        if (written) checkFailure(tmp, 0);
        // Valid texture format, invalid compressor: HapDecode returns Bad_Frame.
        const auto originalType = bytes[sample.offset + 3];
        bytes[sample.offset + 3] &= 0x0F;
        written = writeBytes(tmp, bytes);
        check("bad-frame fixture written", written);
        if (written) checkBadFrame(tmp);
        // An oversized Snappy output is rejected during frame validation too.
        bytes[sample.offset + 3] = (originalType & 0x0F) | 0xB0;
        const size_t headerSize = (bytes[sample.offset] == 0 &&
                                   bytes[sample.offset + 1] == 0 &&
                                   bytes[sample.offset + 2] == 0) ? 8 : 4;
        bytes[sample.offset + headerSize] = static_cast<char>(0x80);
        bytes[sample.offset + headerSize + 1] = static_cast<char>(0x80);
        bytes[sample.offset + headerSize + 2] = 0x04; // 65536 bytes (varint)
        written = writeBytes(tmp, bytes);
        check("decoder failure fixture written", written);
        if (written) checkBadFrame(tmp);
        // Corrupt the first sample's chunk table while preserving its texture header.
        bytes = readBytes(source);
        const auto first = track->samples[0];
        vector<char> badFirst(first.size, 0);
        if (first.size >= 37 && first.size - 4 < 0x1000000) {
            const auto length = first.size - 4;
            for (int i = 0; i < 3; ++i) badFirst[i] = char(length >> (8 * i));
            badFirst[3] = char(0xcb);
            badFirst[4] = 21; badFirst[7] = 1; // Instructions container.
            badFirst[8] = 1; badFirst[11] = 2; badFirst[12] = char(0xa);
            badFirst[13] = 4; badFirst[16] = 3; badFirst[17] = 8;
            badFirst[21] = 4; badFirst[24] = 4; badFirst[27] = 0x10; // Offset 0x100000.
            std::copy(badFirst.begin(), badFirst.end(), bytes.begin() + first.offset);
            written = writeBytes(tmp, bytes);
            check("bad first table fixture written", written);
            if (written) checkBadFirstFrame(tmp);
        } else {
            check("bad first table fixture fits sample", false);
        }
        error_code ec;
        fs::remove(tmp, ec);
        exitApp();
    }
private:
    void checkBadFirstFrame(const fs::path& path) {
        tcx::hap::Player player;
        int warnings = 0;
        auto logger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.level == LogLevel::Warning && log.message.find("[HapDecoder]") == 0) ++warnings;
        });
        const bool loaded = bool(player.load(path));
        check("bad first table loads from texture header", loaded && warnings == 0 && player.getInvalidFrameCount() == 0);
        if (!loaded) return;
        player.play();
        player.setFrame(0); // First sample (frame 1).
        check("first sample rejected with Warning and counter", warnings == 1 && player.getInvalidFrameCount() == 1 &&
              !player.hasError() && player.isPlaying());
        player.setFrame(1); // Second sample (frame 2).
        check("second sample after bad first table decodes", player.isFrameNew() && player.getCurrentFrame() == 1 &&
              player.getInvalidFrameCount() == 1 && warnings == 1 && !player.hasError());
        tcx::hap::Player moved(std::move(player));
        check("player move construction carries invalid count", moved.getInvalidFrameCount() == 1 &&
              moved.getInvalidFrameCount() == 1 && moved.getCurrentFrame() == 1);
        moved.setFrame(0);
        check("player move construction carries warning state", moved.getInvalidFrameCount() == 2 && warnings == 1);
        tcx::hap::Player destination;
        const bool destinationLoaded = bool(destination.load(path));
        check("move assignment destination loads", destinationLoaded);
        if (!destinationLoaded) return;
        for (int i = 0; i < 3; ++i) destination.setFrame(0);
        check("move assignment destination has independent count", destination.getInvalidFrameCount() == 3 && warnings == 2);
        destination = std::move(moved);
        check("player move assignment replaces invalid count", destination.getInvalidFrameCount() == 2 &&
              destination.getInvalidFrameCount() == 2 && destination.getCurrentFrame() == 1);
        destination.setFrame(0);
        check("player move assignment carries warning state", destination.getInvalidFrameCount() == 3 && warnings == 2);
        destination.setFrame(1);
        check("moved player recovers on valid sample", destination.isFrameNew() && destination.getCurrentFrame() == 1 &&
              destination.getInvalidFrameCount() == 3 && warnings == 2 && !destination.hasError());
        destination.resetStats();
        destination.close();
        check("player stats reset and close preserve invalid count", destination.getInvalidFrameCount() == 3);
        const bool reloaded = bool(destination.load(path));
        check("player reload preserves invalid count", reloaded && destination.getInvalidFrameCount() == 3);
        if (!reloaded) return;
        destination.setFrame(0);
        check("player reload preserves warning state", destination.getInvalidFrameCount() == 4 && warnings == 2);
        tcx::hap::Player fresh;
        const bool freshLoaded = bool(fresh.load(path));
        check("fresh move source loads", freshLoaded);
        if (!freshLoaded) return;
        destination = std::move(fresh);
        check("move assignment replaces prior warning state", destination.getInvalidFrameCount() == 0);
        destination.setFrame(0);
        check("move assigned fresh decoder warns on first rejection", destination.getInvalidFrameCount() == 1 && warnings == 3);
    }

    void checkBadFrame(const fs::path& path) {
        tcx::hap::Player player;
        if (!player.load(path)) { check("bad-frame fixture loads", false); return; }
        player.play();
        player.setFrame(1);
        const auto frame = player.getCurrentFrame();
        Fbo fbo;
        fbo.allocate(4, 4);
        const auto drawnPixels = [&] {
            fbo.begin();
            clear(0, 0, 0, 1);
            player.draw(0, 0, 4, 4);
            fbo.end();
            vector<uint8_t> pixels(4 * 4 * 4);
            check("HAP retained-frame readback", fbo.readPixels(pixels.data()));
            return pixels;
        };
        const auto previousPixels = drawnPixels();
        int events = 0, warnings = 0, errorLogs = 0;
        auto listener = player.onError.listen([&](VideoErrorEventArgs&) { ++events; });
        auto logger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.message.find("[HapPlayer]") != 0 && log.message.find("[HapDecoder]") != 0) return;
            if (log.level == LogLevel::Warning && log.message.find("Skipping invalid HAP frame") != string::npos) {
                ++warnings;
            }
            if (log.level == LogLevel::Error) ++errorLogs;
        });
        player.setFrame(2);
        check("HAP bad frame skipped with warning", warnings == 1 && player.getCurrentFrame() == frame);
        player.update();
        check("HAP bad frame keeps playing without error", player.isPlaying() && !player.hasError() && events == 0 && errorLogs == 0);
        check("HAP invalid frame preserves drawn pixels", drawnPixels() == previousPixels);
        player.setFrame(3);
        check("HAP frame after bad frame decodes", player.isFrameNew() && player.getCurrentFrame() == 3);
        player.setPaused(true);
        for (int i = 0; i < 46; ++i) player.setFrame(2);
        check("HAP bad-frame burst produces only one warning", warnings == 1);
        player.setFrame(2);
        check("HAP repeated invalid frames keep one warning", warnings == 1);
        tcx::hap::Player other;
        check("second HAP player loads", bool(other.load(path)));
        other.setFrame(2);
        check("HAP warning gate is per decoder", warnings == 2);
        player.close();
    }

    void checkFailure(const fs::path& path, int expectedCode) {
        tcx::hap::Player player;
        if (!player.load(path)) { check("error fixture loads", false); return; }
        player.setFrame(0);
        const auto texture = player.getTexture().getImage();
        const auto position = player.getPosition();
        check("HAP first frame ready", player.isReady());
        int events = 0;
        int errorLogs = 0;
        auto logger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.level == LogLevel::Error && log.message.find("[HapPlayer]") == 0) ++errorLogs;
        });
        auto listener = player.onError.listen([&](VideoErrorEventArgs& error) {
            ++events;
            check("HAP failure message and code", !error.message.empty() && error.errorCode == expectedCode);
            check("HAP stopped and logged before callback", !player.isPlaying() && errorLogs == 1);
        });
        player.play();
        player.setFrame(2);
        player.update();
        player.update();
        check("HAP failure reported and logged once", events == 1 && errorLogs == 1 && player.hasError());
        check("HAP error retains frame and position", player.isLoaded() && player.isReady() &&
              player.getTexture().getImage().id == texture.id && player.getPosition() == position);
        player.close();
        check("HAP close clears error", !player.hasError());
    }
};

// A single 4x4 uncompressed HAP-Q block, with a red/opaque raw texture.
// The movie is constructed locally so this regression needs no encoder or audio.
static vector<char> buildShaderFailureMovie(int width = 4, int height = 4, bool bc1 = false) {
    vector<char> frame(bc1 ? size_t(width / 4) * (height / 4) * 8 + 4 : 20, 0);
    frame[0] = 16;
    frame[3] = char(0xAF); // no secondary compression, YCoCg DXT5
    frame[4] = char(255); // BC3 alpha endpoint, all indices select it
    frame[13] = char(0xF8); // BC3 RGB565 endpoint: red
    if (bc1) {
        const size_t bytes = frame.size() - 4;
        for (unsigned i = 0; i < 3; ++i) frame[i] = char(bytes >> (i * 8));
        frame[3] = char(0xAB); // raw BC1
    }
    const auto mdat = makeAtom("mdat", frame);
    vector<char> entry(78, 0);
    entry[7] = 1; // data reference index
    entry[24] = char(width >> 8); entry[25] = char(width);
    entry[26] = char(height >> 8); entry[27] = char(height); // entry excludes atom header
    vector<char> stsd; appendU32(stsd, 0); appendU32(stsd, 1);
    const auto description = makeAtom(bc1 ? "Hap1" : "HapY", entry);
    stsd.insert(stsd.end(), description.begin(), description.end());
    vector<char> stts; appendU32(stts, 0); appendU32(stts, 1);
    appendU32(stts, 1); appendU32(stts, 1);
    vector<char> stsc; appendU32(stsc, 0); appendU32(stsc, 1);
    appendU32(stsc, 1); appendU32(stsc, 1); appendU32(stsc, 1);
    vector<char> stsz; appendU32(stsz, 0); appendU32(stsz, frame.size()); appendU32(stsz, 1);
    vector<char> stco; appendU32(stco, 0); appendU32(stco, 1); appendU32(stco, 8);
    const auto stbl = makeAtom("stbl", concat({makeAtom("stsd", stsd), makeAtom("stts", stts),
        makeAtom("stsc", stsc), makeAtom("stsz", stsz), makeAtom("stco", stco)}));
    vector<char> mdhd; appendU32(mdhd, 0); appendU32(mdhd, 0); appendU32(mdhd, 0);
    appendU32(mdhd, 1); appendU32(mdhd, 1); appendU32(mdhd, 0);
    vector<char> hdlr(8, 0);
    hdlr.insert(hdlr.end(), {'v', 'i', 'd', 'e'}); hdlr.resize(25, 0);
    const auto moov = makeAtom("moov", makeAtom("trak", makeAtom("mdia",
        concat({makeAtom("mdhd", mdhd), makeAtom("hdlr", hdlr), makeAtom("minf", stbl)}))));
    return concat({mdat, moov});
}

class ShaderFailureApp : public App {
public:
    void draw() override {
        const int limit = sg_query_limits().max_image_size_2d;
        const int width = ((limit / 4) + 1) * 4;
        const auto wide = fs::temp_directory_path() / "tcxHap_device_size.mov";
        check("wide BC1 fixture fits MOV dimensions", width <= 65535);
        check("wide BC1 fixture written", writeBytes(wide, buildShaderFailureMovie(width, 4, true)));
        {
            tcx::hap::Player oversized;
            int events = 0;
            auto listener = oversized.onError.listen([&](VideoErrorEventArgs&) { ++events; });
            check("wide BC1 fixture loads for CPU decoding", bool(oversized.load(wide)));
            oversized.setFrame(0);
            oversized.update();
            check("wide BC1 upload reports playback error", oversized.hasError() && events == 1 &&
                !oversized.isPlaying() && !oversized.getTexture().isAllocated());
            oversized.update();
            check("wide BC1 error delivered once", events == 1);
            printf("BC1 fixture: %dx4, device limit %d, %llu bytes\n", width, limit,
                static_cast<unsigned long long>(fs::file_size(wide)));
        }
        fs::remove(wide);
        const auto path = fs::temp_directory_path() / "tcxHap_shader_failure.mov";
        check("HAP-Q shader failure fixture written", writeBytes(path, buildShaderFailureMovie()));
        tcx::hap::Player player, other;
        if (!player.load(path) || !other.load(path)) {
            check("HAP-Q shader failure fixture loads", false);
            fs::remove(path);
            exitApp();
            return;
        }
        player.setFrame(0);
        other.setFrame(0);
        Fbo fbo;
        fbo.allocate(4, 4);
        // Warm the Fbo and the ordinary texture path before exhausting the pool.
        fbo.begin();
        player.getTexture().draw(0, 0, 4, 4);
        fbo.end();

        int attempts = 0, errors = 0, warnings = 0;
        string error;
        auto logger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.message.find("[HapPlayer]") != 0) return;
            if (log.message.find("Loading YCoCg shader...") != string::npos) ++attempts;
            if (log.level == LogLevel::Error) { ++errors; error = log.message; }
            if (log.level == LogLevel::Warning) ++warnings;
        });
        // Reserve every remaining shader slot. Shader::load must now fail.
        vector<sg_shader> reserved;
        for (;;) {
            const auto shader = sg_alloc_shader();
            if (!shader.id) break;
            reserved.push_back(shader);
        }

        const auto drawMany = [&](const tcx::hap::Player& p) {
            fbo.begin();
            clear(0, 0, 0, 1);
            for (int i = 0; i < 64; ++i) p.draw(0, 0, 4, 4);
            fbo.end();
        };
        drawMany(player);
        check("HAP-Q: 64 draws attempt and report failure once",
              attempts == 1 && errors == 1 && warnings == 0);
        check("HAP-Q: error explains fallback and retry boundary",
              error.find("without color conversion until the next load()") != string::npos);
        unsigned char pixels[4 * 4 * 4] = {};
        const bool read = fbo.readPixels(pixels);
        bool red = read;
        for (int i = 0; i < 16; ++i) {
            red &= pixels[4 * i] == 255 && pixels[4 * i + 1] == 0 &&
                   pixels[4 * i + 2] == 0 && pixels[4 * i + 3] == 255;
        }
        check("HAP-Q: failed shader still draws the raw texture", red);
        drawMany(other);
        check("HAP-Q: failure is remembered separately for each player", attempts == 2 && errors == 2);
        check("HAP-Q: reload succeeds with the shader pool full", bool(player.load(path)));
        player.setFrame(0);
        drawMany(player);
        check("HAP-Q: reload allows exactly one more failed attempt", attempts == 3 && errors == 3);

        for (auto shader : reserved) sg_dealloc_shader(shader);
        drawMany(player);
        check("HAP-Q: available resources alone do not trigger a retry", attempts == 3 && errors == 3);
        tcx::hap::Player moved(std::move(player));
        drawMany(moved);
        other = std::move(moved);
        drawMany(other);
        check("HAP-Q: moves preserve the remembered failure", attempts == 3 && errors == 3);
        check("HAP-Q: reload after resources recover succeeds", bool(other.load(path)));
        other.setFrame(0);
        drawMany(other);
        check("HAP-Q: next load retries successfully once", attempts == 4 && errors == 3 && warnings == 0);
        tcx::hap::Player loaded(std::move(other));
        drawMany(loaded);
        check("HAP-Q: moves preserve a successfully loaded shader", attempts == 4 && errors == 3);
        int pixelsWarnings = 0;
        auto pixelsLogger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.level == LogLevel::Warning && log.message ==
                "[HapPlayer] getPixels() is empty for Hap video. Draw the video into an Fbo and use fbo.readPixels().") {
                ++pixelsWarnings;
            }
        });
        check("Hap Pixels empty after load and draw", !loaded.getPixels().isAllocated());
        check("Hap Pixels still empty on repeated access", !loaded.getPixels().isAllocated());
        check("Hap Pixels warns once per player", pixelsWarnings == 1);
        loaded.close();
        check("Hap pixels empty after close", !loaded.getPixels().isAllocated());
        check("Hap Pixels does not warn after close", pixelsWarnings == 1);
        fs::remove(path);
        exitApp();
    }
};

int runRecordedFormatsTests();

int main(int argc, char** argv) {
    static_assert(std::is_same_v<decltype(std::declval<tcx::hap::Player&>().getPixels()), const tc::Pixels&>);
    static_assert(std::is_same_v<decltype(std::declval<const tcx::hap::Player&>().getPixels()), const tc::Pixels&>);
    {
        int warnings = 0;
        auto logger = getLogger().onLog.listen([&](LogEventArgs& log) {
            if (log.level == LogLevel::Warning && log.message.find("[HapPlayer]") == 0) ++warnings;
        });
        tcx::hap::Player player;
        check("Hap pixels empty before load", !player.getPixels().isAllocated());
        player.close();
        check("Hap pixels empty after close", !player.getPixels().isAllocated());
        check("Hap Pixels does not warn before load or after close", warnings == 0);
    }

    if (argc > 1 && string(argv[1]) == "--recorded-formats") return runRecordedFormatsTests();
    g_fail += runRecordedFormatsTests();
    if (argc > 1 && string(argv[1]) == "--shader-failure") {
        WindowSettings settings;
        settings.setSize(64, 64);
        settings.setHighDpi(false);
        return tcCoreTest::runDisplayTest<ShaderFailureApp>(settings, g_fail);
    }
    if (argc > 1 && string(argv[1]) == "--playback-errors") {
        WindowSettings settings;
        settings.setSize(64, 64);
        settings.setHighDpi(false);
        return tcCoreTest::runDisplayTest<PlaybackErrorApp>(settings, g_fail);
    }
    g_fail += runVideoTests();
    g_fail += runChunkTableTests();
    const fs::path data = fs::path(getDataPath(""));
    printf("data: %s\n", data.string().c_str());

    const Decoded ref = decode(data / "sine_sowt.mov");
    check("sowt: decodes", ref.ok);
    check("sowt: fourcc 'sowt', little-endian 16-bit",
          ref.fourcc == FOURCC_SOWT && !ref.bigEndian && !ref.floatPcm);
    check("sowt: 1 ch, 48000 Hz, 0.5 s",
          ref.buffer.channels == 1 && ref.buffer.sampleRate == 48000 &&
          ref.buffer.numSamples == 24000,
          to_string(ref.buffer.channels) + " ch, " + to_string(ref.buffer.sampleRate) +
          " Hz, " + to_string(ref.buffer.numSamples) + " frames");
    double peak = 0.0, rms = 0.0;
    peakRms(ref.buffer, peak, rms);
    check("sowt: -6 dB sine (peak ~0.5, rms ~0.35)",
          fabs(peak - 0.501) < 0.01 && fabs(rms - 0.354) < 0.01,
          "peak " + to_string(peak) + ", rms " + to_string(rms));
    if (!ref.ok || ref.buffer.samples.empty()) {
        printf("\nFAILED (no reference)\n");
        return 1;
    }

    struct Case {
        const char* file;
        const char* name;
        uint32_t fourcc;
        bool bigEndian;
        bool floatPcm;
        double tolerance;
    };
    const Case cases[] = {
        {"sine_twos.mov", "twos", FOURCC_TWOS, true, false, 0.0},
        {"sine_fl32be.mov", "fl32 (enda 0)", FOURCC_FL32, true, true, 1.0 / 32768.0},
        {"sine_fl32le_enda.mov", "fl32 + enda 1", FOURCC_FL32, false, true, 1.0 / 32768.0},
    };
    for (const Case& c : cases) {
        const Decoded d = decode(data / c.file);
        const string n = c.name;
        check(n + ": decodes", d.ok);
        check(n + ": fourcc and byte order",
              d.fourcc == c.fourcc && d.bigEndian == c.bigEndian && d.floatPcm == c.floatPcm,
              MovParser::fourccToString(d.fourcc) + (d.bigEndian ? " BE" : " LE"));
        const double diff = maxDiff(d.buffer, ref.buffer);
        check(n + ": samples match sowt", diff >= 0.0 && diff <= c.tolerance,
              "max diff " + to_string(diff * 32768.0) + "/32768");
    }

    // 'fl32' without any 'enda' atom: big-endian by default
    const fs::path tmp = fs::temp_directory_path() / "tcxHap_sine_fl32_no_enda.mov";
    int renamed = 0;
    const bool written = writeWithoutEnda(data / "sine_fl32be.mov", tmp, renamed);
    check("fl32 (no enda): test file written", written && renamed == 1,
          to_string(renamed) + " 'enda' atoms renamed");
    if (written) {
        const Decoded d = decode(tmp);
        check("fl32 (no enda): decodes", d.ok);
        check("fl32 (no enda): read as big-endian", d.fourcc == FOURCC_FL32 && d.bigEndian);
        const double diff = maxDiff(d.buffer, ref.buffer);
        check("fl32 (no enda): samples match sowt", diff >= 0.0 && diff <= 1.0 / 32768.0,
              "max diff " + to_string(diff * 32768.0) + "/32768");
        error_code ec;
        fs::remove(tmp, ec);
    }

    // 'fl32' whose 'enda' (set to 1) sits in a 'wave' inside 'wave': 'wave'
    // is read one level deep, so that 'enda' is not used and the samples
    // (big-endian in this file) are read as big-endian, the 'fl32' default
    const fs::path nested = fs::temp_directory_path() / "tcxHap_sine_fl32_nested_wave.mov";
    const bool nestedWritten = writeWithNestedWaveEnda(data / "sine_fl32be.mov", nested);
    check("fl32 (enda in a nested wave): test file written", nestedWritten);
    if (nestedWritten) {
        const Decoded d = decode(nested);
        check("fl32 (enda in a nested wave): decodes", d.ok);
        check("fl32 (enda in a nested wave): read as big-endian",
              d.fourcc == FOURCC_FL32 && d.bigEndian);
        const double diff = maxDiff(d.buffer, ref.buffer);
        check("fl32 (enda in a nested wave): samples match sowt",
              diff >= 0.0 && diff <= 1.0 / 32768.0,
              "max diff " + to_string(diff * 32768.0) + "/32768");
        error_code ec;
        fs::remove(nested, ec);
    }

    sampleTableTests(data);
    pcmTableTests(data);
    clockTests();

    printf("\n%s (%d failure%s)\n", g_fail ? "FAILED" : "ALL PASSED", g_fail, g_fail == 1 ? "" : "s");
    return g_fail ? 1 : 0;
}
