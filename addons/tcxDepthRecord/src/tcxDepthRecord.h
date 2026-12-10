#pragma once

// =============================================================================
// tcxDepthRecord.h - record & replay depth recordings (.tcdc)
// =============================================================================
//
// Built on tcxDepthCamera's canonical tcx::depthcamera::Frame, so it records ANY tcx::depthcamera::Camera
// and replays the result through the same tcx::depthcamera::Camera interface.
//
//   #include <tcxDepthRecord.h>
//   using namespace tcx;
//
//   // record
//   Recorder rec; rec.start("clip.tcdc");
//   cam->update(); if (cam->isFrameNew()) rec.record(*cam);
//   rec.stop();
//
//   // replay (same interface as a live camera)
//   shared_ptr<tcx::depthcamera::Camera> p = make_shared<PlaybackCamera>("clip.tcdc");
//   p->enableDepth(); p->enableColor(); p->setup();
//   p->update(); p->toMesh({.colors = true}).draw();
//
// Compression goes through core's trussc::compress (depth = hi/lo + LZ4, color =
// LZ4; both lossless). Codecs are tagged in the file, so QOI / JPEG-XS / zstd
// can be added later without a format change.
//
// Headers:
//   tcxDepthRecordFormat.h - the .tcdc format + read/write helpers
//   tcxDepthRecorder.h     - Recorder (sink)
//   tcxDepthPlayback.h     - PlaybackCamera (source : tcx::depthcamera::Camera)
//
// =============================================================================

#include "tcxDepthRecordFormat.h"
#include "tcxDepthRecorder.h"
#include "tcxDepthPlayback.h"
