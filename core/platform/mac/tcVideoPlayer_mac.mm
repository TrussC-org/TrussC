// =============================================================================
// tcVideoPlayer_mac.mm - VideoPlayer macOS implementation (AVFoundation)
// =============================================================================
// AVPlayerItemVideoOutput supplies BGRA pixel buffers, converted to RGBA on
// the CPU and copied to VideoPlayer's pixel buffer with optional gamma correction.
// VideoPlayer::update() uploads that buffer to a sokol_gfx texture.

#import <Foundation/Foundation.h>
#import <AVFoundation/AVFoundation.h>
#import <CoreVideo/CoreVideo.h>

#include "TrussC.h"
#include "tc/video/internal/tcVideoRotation.h"
#include "../metal/tcVideoAsyncLoad.h"

// Text of an Objective-C object (NSString, NSError, ...) for the Logger: its
// description as UTF-8, or "(null)" for nil (what %@ formatting printed).
static std::string tcLogText(id obj) {
    if (!obj) return "(null)";
    const char* text = [[obj description] UTF8String];
    return text ? std::string(text) : std::string();
}

// AVAsset's synchronous `tracksWithMediaType:` and AVAssetImageGenerator's
// `copyCGImageAtTime:` are deprecated in macOS 15.0 in favor of async
// completion-handler variants. Migrating the codebase to the async APIs is
// tracked on the roadmap ("macOS deprecated API migration"); until that lands
// the sync call sites need to keep compiling cleanly across our supported
// macOS versions (which include pre-15 systems where the async APIs are
// either unavailable or require additional gating). Funnel both calls through
// a single helper so the suppression sits in one place and the rest of the
// file stays free of pragma noise.
NS_INLINE NSArray<AVAssetTrack*>* tcv_tracks_with_media_type(AVAsset* asset, NSString* mediaType) {
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return [asset tracksWithMediaType:mediaType];
    #pragma clang diagnostic pop
}

NS_INLINE CGImageRef tcv_copy_cgimage_at_time(AVAssetImageGenerator* gen,
                                              CMTime requestTime,
                                              CMTime* actualTime,
                                              NSError** error) CF_RETURNS_RETAINED {
    #pragma clang diagnostic push
    #pragma clang diagnostic ignored "-Wdeprecated-declarations"
    return [gen copyCGImageAtTime:requestTime actualTime:actualTime error:error];
    #pragma clang diagnostic pop
}

// =============================================================================
// Internal Objective-C class for AVFoundation handling
// =============================================================================
@interface TCVideoPlayerImpl : NSObject {
@public
    trussc::internal::VideoErrorQueue playbackErrors_;
    std::shared_ptr<trussc::internal::VideoDecodeStatus> status_;
}

@property (nonatomic, strong) AVPlayer* player;
@property (nonatomic, strong) AVPlayerItem* playerItem;
@property (nonatomic, strong) AVPlayerItemVideoOutput* videoOutput;
@property (nonatomic, strong) AVAsset* asset;

@property (nonatomic, assign) int rotationDeg;
@property (nonatomic, assign) NSInteger videoWidth;
@property (nonatomic, assign) NSInteger videoHeight;
@property (nonatomic, assign) float frameRate;
@property (nonatomic, assign) float duration;

@property (nonatomic, assign) BOOL isReady;
@property (nonatomic, assign) BOOL isFinished;
@property (nonatomic, assign) BOOL hasNewFrame;
@property (nonatomic, assign) BOOL loop;
@property (nonatomic, assign) BOOL sizeMismatchWarned;   // warn once per load

// Pixel buffer for C++ side
@property (nonatomic, assign) unsigned char* pixelBuffer;
@property (nonatomic, assign) size_t pixelBufferSize;

// Audio track info
@property (nonatomic, assign) BOOL hasAudioTrack;
@property (nonatomic, assign) uint32_t audioCodecFourCC;
@property (nonatomic, assign) int audioSampleRate;
@property (nonatomic, assign) int audioChannels;

- (BOOL)loadWithPath:(NSString*)path;
- (BOOL)loadAsset:(AVAsset*)asset;
- (void)close;
- (void)update;
- (void)play;
- (void)stop;
- (void)setPaused:(BOOL)paused;

- (float)getPosition;
- (void)setPosition:(float)pct;
- (void)setVolume:(float)vol;
- (void)setSpeed:(float)speed;

- (int)getCurrentFrame;
- (int)getTotalFrames;
- (void)setFrame:(int)frame;
- (void)nextFrame;
- (void)previousFrame;

// Audio extraction
- (std::vector<uint8_t>)extractAudioData;

@end

@implementation TCVideoPlayerImpl

- (instancetype)init {
    self = [super init];
    if (self) {
        status_ = std::make_shared<trussc::internal::VideoDecodeStatus>();
        _player = nil;
        _playerItem = nil;
        _videoOutput = nil;
        _asset = nil;

        _videoWidth = 0;
        _videoHeight = 0;
        _frameRate = 0;
        _duration = 0;

        _isReady = NO;
        _isFinished = NO;
        _hasNewFrame = NO;
        _loop = NO;
        _sizeMismatchWarned = NO;

        _pixelBuffer = nullptr;
        _pixelBufferSize = 0;

        _hasAudioTrack = NO;
        _audioCodecFourCC = 0;
        _audioSampleRate = 0;
        _audioChannels = 0;
    }
    return self;
}

- (void)dealloc {
    [self close];
}

- (BOOL)loadWithPath:(NSString*)path {
    // Close previous video if any
    [self close];

    // Create file URL
    NSURL* url = [NSURL fileURLWithPath:path];
    if (!url) {
        trussc::logError("VideoPlayer") << "Failed to create URL for path: " << tcLogText(path);
        return NO;
    }

    // Create asset with precise timing
    NSDictionary* options = @{
        AVURLAssetPreferPreciseDurationAndTimingKey: @(YES)
    };
    self.asset = [AVURLAsset URLAssetWithURL:url options:options];

    if (!self.asset) {
        trussc::logError("VideoPlayer") << "Failed to create asset";
        return NO;
    }

    // Load tracks synchronously
    dispatch_semaphore_t semaphore = dispatch_semaphore_create(0);
    __block BOOL loadSuccess = NO;

    [self.asset loadValuesAsynchronouslyForKeys:@[@"tracks", @"duration"]
                              completionHandler:^{
        NSError* error = nil;
        AVKeyValueStatus status = [self.asset statusOfValueForKey:@"tracks" error:&error];

        if (status == AVKeyValueStatusLoaded) {
            loadSuccess = YES;
        } else {
            trussc::logError("VideoPlayer") << "Failed to load tracks: " << tcLogText(error);
        }

        dispatch_semaphore_signal(semaphore);
    }];

    // Wait for loading to complete
    dispatch_semaphore_wait(semaphore, DISPATCH_TIME_FOREVER);

    if (!loadSuccess) {
        self.asset = nil;
        return NO;
    }

    return [self loadAsset:self.asset];
}

// Both entry points share setup; the asynchronous caller supplies loaded keys.
- (BOOL)loadAsset:(AVAsset*)asset {
    self.asset = asset;

    // Get video track info
    NSArray* videoTracks = tcv_tracks_with_media_type(self.asset, AVMediaTypeVideo);
    if (videoTracks.count == 0) {
        trussc::logError("VideoPlayer") << "No video tracks found";
        self.asset = nil;
        return NO;
    }

    AVAssetTrack* videoTrack = videoTracks[0];
    CGSize naturalSize = videoTrack.naturalSize;
    size_t metadataBytes = 0;
    if (!std::isfinite(naturalSize.width) || !std::isfinite(naturalSize.height) ||
        naturalSize.width <= 0 || naturalSize.height <= 0 ||
        naturalSize.width > INT_MAX / 4 || naturalSize.height > INT_MAX ||
        !trussc::internal::VideoDecodeLimits::rgba(int64_t(naturalSize.width), int64_t(naturalSize.height), metadataBytes)) {
        status_->reject(metadataBytes, 0);
        status_->warn(); self.asset = nil; return NO;
    }

    CGAffineTransform transform = videoTrack.preferredTransform;
    const auto rotation = trussc::internal::VideoRotation::fromMatrix(
        transform.a, transform.b, transform.c, transform.d);
    _rotationDeg = rotation.degrees;
    int outputWidth = int(naturalSize.width), outputHeight = int(naturalSize.height);
    rotation.size(outputWidth, outputHeight);
    const CGSize outputSize = CGSizeMake(outputWidth, outputHeight);
    // Bound (external input): quarter turns/reflection preserve the encoded area; size both CPU buffers from the admitted output layout.
    size_t outputBytes = 0;
    if (!std::isfinite(outputSize.width) || !std::isfinite(outputSize.height) ||
        outputSize.width <= 0 || outputSize.height <= 0 ||
        outputSize.width > INT_MAX / 4 || outputSize.height > INT_MAX ||
        !trussc::internal::VideoDecodeLimits::rgba(int64_t(outputSize.width), int64_t(outputSize.height), outputBytes)) {
        status_->reject(outputBytes, 0); self.asset = nil; return NO;
    }
    _videoWidth = (NSInteger)outputSize.width;
    _videoHeight = (NSInteger)outputSize.height;

    _frameRate = videoTrack.nominalFrameRate;
    _duration = (float)CMTimeGetSeconds(self.asset.duration);

    trussc::logVerbose("VideoPlayer") << "Loaded " << (long)_videoWidth << "x" << (long)_videoHeight
        << " @ " << trussc::toString(_frameRate, 2) << " fps, duration: "
        << trussc::toString(_duration, 2) << " sec";

    // Get audio track info
    NSArray* audioTracks = tcv_tracks_with_media_type(self.asset, AVMediaTypeAudio);
    if (audioTracks.count > 0) {
        AVAssetTrack* audioTrack = audioTracks[0];
        _hasAudioTrack = YES;

        // Get audio format descriptions
        NSArray* formatDescriptions = audioTrack.formatDescriptions;
        if (formatDescriptions.count > 0) {
            CMAudioFormatDescriptionRef desc = (__bridge CMAudioFormatDescriptionRef)formatDescriptions[0];
            const AudioStreamBasicDescription* asbd = CMAudioFormatDescriptionGetStreamBasicDescription(desc);
            if (asbd) {
                _audioSampleRate = (int)asbd->mSampleRate;
                _audioChannels = (int)asbd->mChannelsPerFrame;
            }

            // Get codec FourCC
            FourCharCode mediaSubType = CMFormatDescriptionGetMediaSubType(desc);
            _audioCodecFourCC = mediaSubType;

            trussc::logVerbose("VideoPlayer") << "Audio track found - codec: "
                  << (char)(mediaSubType >> 24) << (char)(mediaSubType >> 16)
                  << (char)(mediaSubType >> 8) << (char)mediaSubType
                  << ", " << _audioSampleRate << " Hz, " << _audioChannels << " ch";
        }
    }

    // Create player item
    self.playerItem = [AVPlayerItem playerItemWithAsset:self.asset];
    if (rotation.active()) {
        // Apply the same quarter turn/reflection as Linux before copying frames.
        self.playerItem.videoComposition = trussc::internal::videoDisplayComposition(self.asset, videoTrack);
    }
    if (!self.playerItem) {
        trussc::logError("VideoPlayer") << "Failed to create player item";
        self.asset = nil;
        return NO;
    }

    // Create video output (BGRA format for macOS)
    NSDictionary* pixelBufferAttributes = @{
        (id)kCVPixelBufferPixelFormatTypeKey: @(kCVPixelFormatType_32BGRA)
    };
    self.videoOutput = [[AVPlayerItemVideoOutput alloc]
                        initWithPixelBufferAttributes:pixelBufferAttributes];

    if (!self.videoOutput) {
        trussc::logError("VideoPlayer") << "Failed to create video output";
        self.playerItem = nil;
        self.asset = nil;
        return NO;
    }

    self.videoOutput.suppressesPlayerRendering = YES;
    [self.playerItem addOutput:self.videoOutput];

    // Create player
    self.player = [AVPlayer playerWithPlayerItem:self.playerItem];
    if (!self.player) {
        trussc::logError("VideoPlayer") << "Failed to create player";
        [self.playerItem removeOutput:self.videoOutput];
        self.videoOutput = nil;
        self.playerItem = nil;
        self.asset = nil;
        return NO;
    }

    // Observe end of playback
    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(playerDidFinishPlaying:)
                                                 name:AVPlayerItemDidPlayToEndTimeNotification
                                               object:self.playerItem];

    [[NSNotificationCenter defaultCenter] addObserver:self
                                             selector:@selector(playerFailedToFinish:)
                                                 name:AVPlayerItemFailedToPlayToEndTimeNotification
                                               object:self.playerItem];

    // Allocate pixel buffer (RGBA)
    _pixelBufferSize = outputBytes;
    _pixelBuffer = new (std::nothrow) unsigned char[_pixelBufferSize];
    if (!_pixelBuffer) { [self close]; return NO; }
    memset(_pixelBuffer, 0, _pixelBufferSize);

    _isReady = YES;
    _isFinished = NO;

    return YES;
}

- (void)close {
    if (self.player) {
        [self.player pause];
    }

    [[NSNotificationCenter defaultCenter] removeObserver:self];

    if (self.playerItem && self.videoOutput) {
        [self.playerItem removeOutput:self.videoOutput];
    }

    self.player = nil;
    self.playerItem = nil;
    self.videoOutput = nil;
    self.asset = nil;

    if (_pixelBuffer) {
        delete[] _pixelBuffer;
        _pixelBuffer = nullptr;
        _pixelBufferSize = 0;
    }

    _videoWidth = 0;
    _videoHeight = 0;
    _frameRate = 0;
    _duration = 0;
    _isReady = NO;
    _isFinished = NO;
    _hasNewFrame = NO;
    _sizeMismatchWarned = NO;
}

- (void)playerFailedToFinish:(NSNotification*)notification {
    NSError* error = notification.userInfo[AVPlayerItemFailedToPlayToEndTimeErrorKey];
    playbackErrors_.report(error ? tcLogText(error.localizedDescription) : "Video playback failed",
                           error ? static_cast<int64_t>(error.code) : 0);
}

- (void)playerDidFinishPlaying:(NSNotification*)notification {
    _isFinished = YES;

    if (_loop) {
        // Loop: seek to start and play
        [self.player seekToTime:kCMTimeZero
                toleranceBefore:kCMTimeZero
                 toleranceAfter:kCMTimeZero];
        [self.player play];
        _isFinished = NO;
    }
}

- (void)update {
    _hasNewFrame = NO;
    if (!_isReady || !self.videoOutput) {
        _hasNewFrame = NO;
        return;
    }

    CMTime currentTime = [self.player currentTime];

    if ([self.videoOutput hasNewPixelBufferForItemTime:currentTime]) {
        CVPixelBufferRef pixelBuffer = [self.videoOutput copyPixelBufferForItemTime:currentTime
                                                               itemTimeForDisplay:NULL];

        if (pixelBuffer) {
            CVPixelBufferLockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);

            size_t width = CVPixelBufferGetWidth(pixelBuffer);
            size_t height = CVPixelBufferGetHeight(pixelBuffer);
            size_t bytesPerRow = CVPixelBufferGetBytesPerRow(pixelBuffer);
            unsigned char* baseAddress = (unsigned char*)CVPixelBufferGetBaseAddress(pixelBuffer);

            if (!baseAddress || CVPixelBufferGetPixelFormatType(pixelBuffer) != kCVPixelFormatType_32BGRA ||
                !trussc::internal::VideoDecodeLimits::rows(width, height, bytesPerRow, CVPixelBufferGetDataSize(pixelBuffer))) {
                status_->reject(CVPixelBufferGetDataSize(pixelBuffer), 0);
                status_->warn();
                playbackErrors_.report("Video frame layout exceeds decode limits", -1);
                CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
                CVBufferRelease(pixelBuffer);
                return;
            }

            // Convert BGRA to RGBA. The decoder's buffer can be slightly larger
            // than the track's naturalSize (e.g. a non-square SAR makes
            // naturalSize 1919 while the coded frame is 1920): copy the
            // overlapping region instead of dropping the frame, which used to
            // freeze playback silently on such files.
            if (_pixelBuffer) {
                if ((width != (size_t)_videoWidth || height != (size_t)_videoHeight)
                        && !_sizeMismatchWarned) {
                    _sizeMismatchWarned = YES;
                    trussc::logWarning("VideoPlayer") << "Decoded frame " << width << "x" << height
                        << " differs from track naturalSize " << (long)_videoWidth
                        << "x" << (long)_videoHeight
                        << " (non-square SAR?); copying the overlapping region";
                }
                size_t copyW = MIN(width, (size_t)_videoWidth);
                size_t copyH = MIN(height, (size_t)_videoHeight);
                for (size_t y = 0; y < copyH; y++) {
                    unsigned char* srcRow = baseAddress + y * bytesPerRow;
                    unsigned char* dstRow = _pixelBuffer + y * (size_t)_videoWidth * 4;

                    // Plain loop on purpose: Apple clang -O3 auto-vectorizes it to
                    // NEON; tc::simd measured no gain here (#1554).
                    for (size_t x = 0; x < copyW; x++) {
                        // BGRA -> RGBA
                        dstRow[x * 4 + 0] = srcRow[x * 4 + 2];  // R <- B
                        dstRow[x * 4 + 1] = srcRow[x * 4 + 1];  // G <- G
                        dstRow[x * 4 + 2] = srcRow[x * 4 + 0];  // B <- R
                        dstRow[x * 4 + 3] = srcRow[x * 4 + 3];  // A <- A
                    }
                }
                _hasNewFrame = YES;
            }

            CVPixelBufferUnlockBaseAddress(pixelBuffer, kCVPixelBufferLock_ReadOnly);
            CVBufferRelease(pixelBuffer);
        }
    } else {
        _hasNewFrame = NO;
    }
}

- (void)play {
    if (!_isReady) return;

    if (_isFinished) {
        // Restart from beginning
        [self.player seekToTime:kCMTimeZero
                toleranceBefore:kCMTimeZero
                 toleranceAfter:kCMTimeZero];
        _isFinished = NO;
    }

    [self.player play];
}

- (void)stop {
    if (!_isReady) return;

    [self.player pause];
    [self.player seekToTime:kCMTimeZero
            toleranceBefore:kCMTimeZero
             toleranceAfter:kCMTimeZero];
    _isFinished = NO;
}

- (void)setPaused:(BOOL)paused {
    if (!_isReady) return;

    if (paused) {
        [self.player pause];
    } else {
        [self.player play];
    }
}

- (float)getPosition {
    if (!_isReady || _duration <= 0) return 0.0f;

    CMTime currentTime = [self.player currentTime];
    float currentSec = (float)CMTimeGetSeconds(currentTime);
    return currentSec / _duration;
}

- (void)setPosition:(float)pct {
    if (!_isReady) return;

    pct = (pct < 0.0f) ? 0.0f : (pct > 1.0f) ? 1.0f : pct;
    float targetSec = pct * _duration;
    CMTime targetTime = CMTimeMakeWithSeconds(targetSec, NSEC_PER_SEC);

    [self.player seekToTime:targetTime
            toleranceBefore:kCMTimeZero
             toleranceAfter:kCMTimeZero];

    _isFinished = NO;
}

- (void)setVolume:(float)vol {
    if (!_isReady) return;
    self.player.volume = vol;
}

- (void)setSpeed:(float)speed {
    if (!_isReady) return;

    // Note: Negative speed (reverse playback) not supported in this version
    if (speed < 0.0f) {
        trussc::logWarning("VideoPlayer") << "Negative speed not supported";
        speed = 0.0f;
    }

    self.player.rate = speed;
}

- (int)getCurrentFrame {
    if (!_isReady || _frameRate <= 0) return 0;

    CMTime currentTime = [self.player currentTime];
    float currentSec = (float)CMTimeGetSeconds(currentTime);
    return (int)(currentSec * _frameRate);
}

- (int)getTotalFrames {
    if (!_isReady || _frameRate <= 0) return 0;
    return (int)(_duration * _frameRate);
}

- (void)setFrame:(int)frame {
    if (!_isReady || _frameRate <= 0) return;

    float pct = (float)frame / (float)[self getTotalFrames];
    [self setPosition:pct];
}

- (void)nextFrame {
    if (!_isReady) return;

    // Use step forward (requires paused state for frame-accurate stepping)
    [self.playerItem stepByCount:1];
}

- (void)previousFrame {
    if (!_isReady) return;

    // Use step backward
    [self.playerItem stepByCount:-1];
}

// Helper: Get sample rate index for ADTS header
static int getADTSSampleRateIndex(int sampleRate) {
    static const int rates[] = {96000, 88200, 64000, 48000, 44100, 32000, 24000, 22050, 16000, 12000, 11025, 8000, 7350};
    for (int i = 0; i < 13; i++) {
        if (rates[i] == sampleRate) return i;
    }
    return 4; // Default to 44100
}

// Helper: Create ADTS header (7 bytes)
static void createADTSHeader(uint8_t* header, int frameLength, int sampleRate, int channels, int profile) {
    int sampleRateIndex = getADTSSampleRateIndex(sampleRate);
    int channelConfig = channels;
    int fullLength = frameLength + 7; // ADTS header is 7 bytes

    // ADTS header structure (7 bytes = 56 bits)
    // Syncword: 12 bits = 0xFFF
    // ID: 1 bit = 0 (MPEG-4)
    // Layer: 2 bits = 0
    // Protection absent: 1 bit = 1 (no CRC)
    // Profile: 2 bits (0=Main, 1=LC, 2=SSR, 3=LTP) - we use profile-1 for ADTS
    // Sample rate index: 4 bits
    // Private: 1 bit = 0
    // Channel config: 3 bits
    // Original: 1 bit = 0
    // Home: 1 bit = 0
    // Copyright ID: 1 bit = 0
    // Copyright start: 1 bit = 0
    // Frame length: 13 bits (includes header)
    // Buffer fullness: 11 bits = 0x7FF (VBR)
    // Number of AAC frames - 1: 2 bits = 0

    int adtsProfile = (profile > 0) ? (profile - 1) : 1; // AAC-LC = 1, ADTS uses profile-1

    header[0] = 0xFF; // Syncword high
    header[1] = 0xF1; // Syncword low (4) + ID (0) + Layer (00) + Protection absent (1)
    header[2] = ((adtsProfile & 0x03) << 6) | ((sampleRateIndex & 0x0F) << 2) | ((channelConfig >> 2) & 0x01);
    header[3] = ((channelConfig & 0x03) << 6) | ((fullLength >> 11) & 0x03);
    header[4] = (fullLength >> 3) & 0xFF;
    header[5] = ((fullLength & 0x07) << 5) | 0x1F; // Buffer fullness high (0x7FF)
    header[6] = 0xFC; // Buffer fullness low + frames - 1
}

- (std::vector<uint8_t>)extractAudioData {
    if (!_hasAudioTrack || !self.asset) {
        return {};
    }

    NSArray* audioTracks = tcv_tracks_with_media_type(self.asset, AVMediaTypeAudio);
    if (audioTracks.count == 0) {
        return {};
    }

    AVAssetTrack* audioTrack = audioTracks[0];

    // Check if this is AAC - we need to add ADTS headers for AAC
    BOOL isAAC = (_audioCodecFourCC == kAudioFormatMPEG4AAC ||
                  _audioCodecFourCC == kAudioFormatMPEG4AAC_HE ||
                  _audioCodecFourCC == kAudioFormatMPEG4AAC_HE_V2 ||
                  _audioCodecFourCC == kAudioFormatMPEG4AAC_LD ||
                  _audioCodecFourCC == kAudioFormatMPEG4AAC_ELD);

    // Create asset reader
    NSError* error = nil;
    AVAssetReader* reader = [[AVAssetReader alloc] initWithAsset:self.asset error:&error];
    if (!reader) {
        trussc::logWarning("VideoPlayer") << "Failed to create asset reader: " << tcLogText(error);
        return {};
    }

    // Create track output (passthrough - no decoding)
    AVAssetReaderTrackOutput* trackOutput = [[AVAssetReaderTrackOutput alloc]
                                              initWithTrack:audioTrack
                                              outputSettings:nil];  // nil = passthrough
    trackOutput.alwaysCopiesSampleData = NO;

    if (![reader canAddOutput:trackOutput]) {
        trussc::logWarning("VideoPlayer") << "Cannot add audio track output";
        return {};
    }
    [reader addOutput:trackOutput];

    // Start reading
    if (![reader startReading]) {
        trussc::logWarning("VideoPlayer") << "Failed to start reading audio: " << tcLogText(reader.error);
        return {};
    }

    // Read all samples
    std::vector<uint8_t> audioData;
    trussc::internal::VideoAudioStorage storage(audioData, *status_);
    struct Warning { trussc::internal::VideoDecodeStatus& status; ~Warning() { status.warn(); } } warning{*status_};
    CMSampleBufferRef sampleBuffer;

    // Get AAC profile from format description (for ADTS header)
    int aacProfile = 2; // Default to AAC-LC

    while ((sampleBuffer = [trackOutput copyNextSampleBuffer])) {
        CMBlockBufferRef blockBuffer = CMSampleBufferGetDataBuffer(sampleBuffer);
        if (blockBuffer) {
            const size_t blockBytes = CMBlockBufferGetDataLength(blockBuffer);
            const CMItemCount count = CMSampleBufferGetNumSamples(sampleBuffer);
            size_t headers = 0;
            if (count < 0 || !trussc::internal::VideoDecodeLimits::product(size_t(count > 0 ? count : 1), isAAC ? 7 : 0, headers) ||
                blockBytes > trussc::internal::VideoDecodeLimits::inputBytes ||
                blockBytes > audioData.max_size() - audioData.size() ||
                headers > audioData.max_size() - audioData.size() - blockBytes) {
                status_->reject(blockBytes, trussc::internal::VideoDecodeLimits::inputBytes);
                CFRelease(sampleBuffer); [reader cancelReading]; return {};
            }

            if (isAAC) {
                size_t offset = 0;
                const CMItemCount packets = count > 0 ? count : 1;
                for (CMItemIndex i = 0; i < packets; ++i) {
                    const size_t packetSize = count > 1 ? CMSampleBufferGetSampleSize(sampleBuffer, i) : blockBytes;
                    if (packetSize > blockBytes - offset || packetSize > trussc::internal::VideoDecodeLimits::adtsPayloadBytes) {
                        status_->reject(packetSize, trussc::internal::VideoDecodeLimits::adtsPayloadBytes);
                        CFRelease(sampleBuffer); [reader cancelReading]; return {};
                    }
                    uint8_t packet[trussc::internal::VideoDecodeLimits::adtsPayloadBytes];
                    uint8_t adtsHeader[7];
                    createADTSHeader(adtsHeader, int(packetSize), _audioSampleRate, _audioChannels, aacProfile);
                    if (CMBlockBufferCopyDataBytes(blockBuffer, offset, packetSize, packet) != noErr ||
                        !storage.append(adtsHeader, 7) || !storage.append(packet, packetSize)) {
                        CFRelease(sampleBuffer); [reader cancelReading]; return {};
                    }
                    offset += packetSize;
                }
                if (offset != blockBytes) {
                    CFRelease(sampleBuffer); [reader cancelReading]; return {};
                }
            } else {
                size_t length = CMBlockBufferGetDataLength(blockBuffer);
                size_t offset = 0;
                uint8_t chunk[4096];
                while (offset < length) {
                    size_t amount = (std::min)(sizeof(chunk), length - offset);
                    if (CMBlockBufferCopyDataBytes(blockBuffer, offset, amount, chunk) != noErr ||
                        !storage.append(chunk, amount)) {
                        CFRelease(sampleBuffer); [reader cancelReading]; return {};
                    }
                    offset += amount;
                }
            }
        }
        CFRelease(sampleBuffer);
    }

    if (reader.status == AVAssetReaderStatusFailed) {
        trussc::logWarning("VideoPlayer") << "Audio extraction failed: " << tcLogText(reader.error);
        return {};
    }

    trussc::logVerbose("VideoPlayer") << "Extracted " << (unsigned long)audioData.size()
        << " bytes of audio data (ADTS: " << (isAAC ? "yes" : "no") << ")";
    return audioData;
}

@end


// =============================================================================
// C++ VideoPlayer platform methods implementation
// =============================================================================

namespace trussc {

void VideoPlayer::prepareAsyncPlatform(const std::shared_ptr<AsyncState>& state) {
    internal::prepareVideoAssetAsync(state);
}

bool VideoPlayer::loadPlatform(const fs::path& path) {
    return loadPreparedPlatform(path, nullptr);
}

bool VideoPlayer::loadPreparedPlatform(const fs::path& path, void* asset) {
    // Create Objective-C implementation
    TCVideoPlayerImpl* impl = [[TCVideoPlayerImpl alloc] init];
    decodeStatus_ = impl->status_;

    NSString* nsPath = [NSString stringWithUTF8String:internal::pathToUtf8(path).c_str()];

    const BOOL loaded = asset ? [impl loadAsset:(__bridge AVAsset*)asset]
                              : [impl loadWithPath:nsPath];
    if (!loaded) {
        return false;
    }

    // Store handle
    platformHandle_ = (__bridge_retained void*)impl;

    // Get video dimensions
    width_ = (int)impl.videoWidth;
    height_ = (int)impl.videoHeight;
    rotationDeg_ = impl.rotationDeg;

    // Allocate pixel buffer
    try { pixels_.allocate(width_, height_, 4); }
    catch (const std::bad_alloc&) { pixels_.clear(); }
    if (!pixels_.isAllocated()) { closePlatform(); return false; }

    return true;
}

void VideoPlayer::closePlatform() {
    if (platformHandle_) {
        TCVideoPlayerImpl* impl = (__bridge_transfer TCVideoPlayerImpl*)platformHandle_;
        [impl close];
        platformHandle_ = nullptr;
    }
}

void VideoPlayer::playPlatform() {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl play];
}

void VideoPlayer::stopPlatform() {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl stop];
}

void VideoPlayer::setPausedPlatform(bool paused) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl setPaused:paused];
}

void VideoPlayer::updatePlatform() {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    if (impl.playerItem.status == AVPlayerItemStatusFailed) {
        NSError* error = impl.playerItem.error;
        impl->playbackErrors_.report(error ? tcLogText(error.localizedDescription) : "Video playback failed",
                                    error ? static_cast<int64_t>(error.code) : 0);
    }
    auto error = impl->playbackErrors_.take();
    if (!error.message.empty()) {
        reportPlaybackError(error.message, error.errorCode);
        return;
    }
    [impl update];

    // Copy pixels from Objective-C side
    if (impl.hasNewFrame && impl.pixelBuffer && pixels_.isAllocated()) {
        std::lock_guard<std::mutex> lock(mutex_);
        
        size_t numPixels = size_t(width_) * height_;
        
        if (std::abs(gammaCorrection_ - 1.0f) > 0.001f) {
            // Apply gamma correction using LUT
            uint8_t lut[256];
            for (int i = 0; i < 256; i++) {
                float v = i / 255.0f;
                // Apply power function: pixel' = pow(pixel, gamma)
                float corrected = std::pow(v, gammaCorrection_);
                lut[i] = static_cast<uint8_t>(std::min(255.0f, std::max(0.0f, corrected * 255.0f)));
            }
            
            unsigned char* src = impl.pixelBuffer;
            unsigned char* dst = pixels_.getData();
            
            for (size_t i = 0; i < numPixels; i++) {
                dst[i*4 + 0] = lut[src[i*4 + 0]]; // R
                dst[i*4 + 1] = lut[src[i*4 + 1]]; // G
                dst[i*4 + 2] = lut[src[i*4 + 2]]; // B
                dst[i*4 + 3] = src[i*4 + 3];      // A
            }
        } else {
            memcpy(pixels_.getData(), impl.pixelBuffer, numPixels * 4);
        }
    }
}

bool VideoPlayer::hasNewFramePlatform() const {
    if (!platformHandle_) return false;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.hasNewFrame;
}

bool VideoPlayer::isFinishedPlatform() const {
    if (!platformHandle_) return false;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.isFinished;
}

float VideoPlayer::getPositionPlatform() const {
    if (!platformHandle_) return 0.0f;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return [impl getPosition];
}

void VideoPlayer::setPositionPlatform(float pct) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl setPosition:pct];
}

float VideoPlayer::getDurationPlatform() const {
    if (!platformHandle_) return 0.0f;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.duration;
}

void VideoPlayer::setVolumePlatform(float vol) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl setVolume:vol];
}

void VideoPlayer::setSpeedPlatform(float speed) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl setSpeed:speed];
}

void VideoPlayer::setLoopPlatform(bool loop) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    impl.loop = loop;
}

float VideoPlayer::getFrameRatePlatform() const {
    if (!platformHandle_) return 0.0f;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.frameRate;
}

int VideoPlayer::getCurrentFramePlatform() const {
    if (!platformHandle_) return 0;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return [impl getCurrentFrame];
}

int VideoPlayer::getTotalFramesPlatform() const {
    if (!platformHandle_) return 0;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return [impl getTotalFrames];
}

void VideoPlayer::setFramePlatform(int frame) {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl setFrame:frame];
}

void VideoPlayer::nextFramePlatform() {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl nextFrame];
}

void VideoPlayer::previousFramePlatform() {
    if (!platformHandle_) return;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    [impl previousFrame];
}

// Audio access platform methods
bool VideoPlayer::hasAudioPlatform() const {
    if (!platformHandle_) return false;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.hasAudioTrack;
}

uint32_t VideoPlayer::getAudioCodecPlatform() const {
    if (!platformHandle_) return 0;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.audioCodecFourCC;
}

int VideoPlayer::getAudioSampleRatePlatform() const {
    if (!platformHandle_) return 0;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.audioSampleRate;
}

int VideoPlayer::getAudioChannelsPlatform() const {
    if (!platformHandle_) return 0;
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;
    return impl.audioChannels;
}

std::vector<uint8_t> VideoPlayer::extractAudioDataPlatform() const {
    if (!platformHandle_) return {};
    TCVideoPlayerImpl* impl = (__bridge TCVideoPlayerImpl*)platformHandle_;

    return [impl extractAudioData];
}

// =============================================================================
// Hardware acceleration info
// =============================================================================
// AVFoundation uses VideoToolbox for hardware decoding on all supported codecs
// (H.264, HEVC, ProRes, etc.). There is no public AVPlayer API to query whether
// a given asset is actually being HW-decoded, so we report "videotoolbox" for
// any loaded video and trust the system to fall back internally if needed.

bool VideoPlayer::isUsingHwAccelPlatform() const {
    return platformHandle_ != nullptr;
}

std::string VideoPlayer::getHwAccelNamePlatform() const {
    return platformHandle_ ? "videotoolbox" : "none";
}

// =============================================================================
// Static frame extraction (thread-safe, no GPU)
// =============================================================================

// Shared implementation for both extract paths. When `exact` is true we ask
// AVAssetImageGenerator for the frame displayed at the exact time (tolerance
// zero); when false we allow it to return the nearest keyframe at or before the
// requested time (tolerance-before = infinity), which is faster.
static bool tcv_extract_frame_mac(const std::string& path, Pixels& outPixels,
                                  float timeSec, float* outDuration, bool exact,
                                  std::shared_ptr<internal::VideoDecodeStatus> status) {
    if (!status) status = std::make_shared<internal::VideoDecodeStatus>();
    struct Warning { internal::VideoDecodeStatus& status; ~Warning() { status.warn(); } } warning{*status};
    @autoreleasepool {
        NSURL* url = [NSURL fileURLWithPath:[NSString stringWithUTF8String:path.c_str()]];
        if (!url) return false;

        AVURLAsset* asset = [AVURLAsset URLAssetWithURL:url options:@{
            AVURLAssetPreferPreciseDurationAndTimingKey: @(YES)
        }];
        if (!asset) return false;

        // Get duration
        float duration = (float)CMTimeGetSeconds(asset.duration);
        if (outDuration) *outDuration = duration;

        // Clamp requested time to valid range
        if (timeSec > duration) timeSec = duration * 0.1f;
        if (timeSec < 0) timeSec = 0;

        // Check video track exists
        NSArray* videoTracks = tcv_tracks_with_media_type(asset, AVMediaTypeVideo);
        if (videoTracks.count == 0) return false;

        AVAssetTrack* track = videoTracks[0];
        CGSize trackSize = track.naturalSize;
        size_t trackBytes = 0;
        if (!std::isfinite(trackSize.width) || !std::isfinite(trackSize.height) ||
            trackSize.width <= 0 || trackSize.height <= 0 ||
            trackSize.width > INT_MAX / 4 || trackSize.height > INT_MAX ||
            !internal::VideoDecodeLimits::rgba(int64_t(trackSize.width), int64_t(trackSize.height), trackBytes)) {
            status->reject(trackBytes, 0); return false;
        }

        AVAssetImageGenerator* generator = [AVAssetImageGenerator assetImageGeneratorWithAsset:asset];
        generator.appliesPreferredTrackTransform = NO;
        generator.videoComposition = internal::videoDisplayComposition(asset, track);
        if (exact) {
            // Frame-accurate: no tolerance either way.
            generator.requestedTimeToleranceBefore = kCMTimeZero;
            generator.requestedTimeToleranceAfter  = kCMTimeZero;
        } else {
            // Nearest keyframe at or before timeSec: allow snapping backwards,
            // never forward. Seek-only, so it is fast but time-approximate.
            generator.requestedTimeToleranceBefore = kCMTimePositiveInfinity;
            generator.requestedTimeToleranceAfter  = kCMTimeZero;
        }

        CMTime requestTime = CMTimeMakeWithSeconds(timeSec, NSEC_PER_SEC);
        NSError* error = nil;
        CGImageRef cgImage = tcv_copy_cgimage_at_time(generator, requestTime, NULL, &error);
        if (!cgImage) {
            if (error) {
                trussc::logWarning("VideoPlayer") << "extractFrame error: " << tcLogText(error);
            }
            return false;
        }

        size_t imageWidth = CGImageGetWidth(cgImage), imageHeight = CGImageGetHeight(cgImage);
        size_t imageBytes = 0, imageSpan = 0;
        if (!internal::VideoDecodeLimits::rgba(int64_t(imageWidth), int64_t(imageHeight), imageBytes) ||
            !internal::VideoDecodeLimits::product(CGImageGetBytesPerRow(cgImage), imageHeight, imageSpan)) {
            status->reject((std::max)(imageBytes, imageSpan), 0);
            CGImageRelease(cgImage); return false;
        }
        int w = int(imageWidth), h = int(imageHeight);

        // Draw into RGBA bitmap context. Use the image's OWN color space so
        // CoreGraphics performs no color conversion - this matches the playback
        // path (AVPlayerItemVideoOutput emits BGRA in the video's color space,
        // unmanaged), so a poster extracted here is pixel-consistent with the
        // live frames that replace it. DeviceRGB here would color-match to the
        // display profile and come out ~2% brighter than playback.
        Pixels decoded;
        try { decoded.allocate(w, h, 4); }
        catch (const std::bad_alloc&) {
            status->reject(imageBytes, 0);
            CGImageRelease(cgImage); return false;
        }
        CGColorSpaceRef srcSpace = CGImageGetColorSpace(cgImage);
        bool srcUsable = srcSpace && CGColorSpaceGetModel(srcSpace) == kCGColorSpaceModelRGB;
        CGColorSpaceRef colorSpace =
            srcUsable ? CGColorSpaceRetain(srcSpace) : CGColorSpaceCreateDeviceRGB();
        CGContextRef ctx = CGBitmapContextCreate(
            decoded.getData(), w, h, 8, w * 4,
            colorSpace,
            (CGBitmapInfo)kCGImageAlphaPremultipliedLast | kCGBitmapByteOrder32Big);

        if (!ctx) { CGColorSpaceRelease(colorSpace); CGImageRelease(cgImage); return false; }
        CGContextDrawImage(ctx, CGRectMake(0, 0, w, h), cgImage);

        CGContextRelease(ctx);
        CGColorSpaceRelease(colorSpace);
        CGImageRelease(cgImage);

        outPixels = std::move(decoded);
        return true;
    }
}

bool VideoPlayer::extractFramePlatform(const fs::path& path, Pixels& outPixels,
                                       float timeSec, float* outDuration, std::shared_ptr<internal::VideoDecodeStatus> status) {
    return tcv_extract_frame_mac(internal::pathToUtf8(path), outPixels, timeSec, outDuration, /*exact=*/true, status);
}

bool VideoPlayer::extractKeyFramePlatform(const fs::path& path, Pixels& outPixels,
                                          float timeSec, float* outDuration, std::shared_ptr<internal::VideoDecodeStatus> status) {
    if (!status) status = std::make_shared<internal::VideoDecodeStatus>();
    const uint64_t previousRejections = status->rejected();
    std::string p = internal::pathToUtf8(path);
    if (tcv_extract_frame_mac(p, outPixels, timeSec, outDuration, /*exact=*/false, status)) {
        return true;
    }
    // No keyframe reachable — fall back to an exact decode.
    if (status->rejected() != previousRejections) return false;
    return tcv_extract_frame_mac(p, outPixels, timeSec, outDuration, /*exact=*/true, status);
}

} // namespace trussc
