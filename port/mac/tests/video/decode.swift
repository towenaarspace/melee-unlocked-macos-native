// SPDX-License-Identifier: GPL-2.0-or-later
// Read both tracks to exhaustion without creating a player or an audio device.
import AVFoundation
let asset = AVURLAsset(url: URL(fileURLWithPath: CommandLine.arguments[1]))
var summary: [String: Any] = [:]
for kind in [AVMediaType.video, AVMediaType.audio] {
    let tracks = try await asset.loadTracks(withMediaType: kind)
    guard tracks.count == 1, let track = tracks.first else { exit(1) }
    let reader = try AVAssetReader(asset: asset)
    let settings: [String:Any] = kind == .video
        ? [kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_32BGRA]
        : [AVFormatIDKey: kAudioFormatLinearPCM]
    let output = AVAssetReaderTrackOutput(track: track, outputSettings: settings)
    reader.add(output)
    guard reader.startReading() else { exit(2) }
    var count = 0
    var last = -Double.infinity
    while let sample = output.copyNextSampleBuffer() {
        let time = CMSampleBufferGetPresentationTimeStamp(sample).seconds
        guard time.isFinite, time > last else { exit(3) }
        last = time
        count += CMSampleBufferGetNumSamples(sample)
    }
    guard count > 0 && reader.status == .completed else { exit(4) }
    if kind == .video {
        let fps = try await track.load(.nominalFrameRate)
        let size = try await track.load(.naturalSize)
        guard abs(fps - 60) < 0.05 && size.width > 0 && size.height > 0 else { exit(5) }
        summary["frames"] = count
        summary["fps"] = fps
        summary["width"] = size.width
        summary["height"] = size.height
    } else {
        let formats = try await track.load(.formatDescriptions)
        guard let format = formats.first, let stream = CMAudioFormatDescriptionGetStreamBasicDescription(format) else { exit(6) }
        summary["samples"] = count
        summary["channels"] = Int(stream.pointee.mChannelsPerFrame)
        summary["sample_rate"] = stream.pointee.mSampleRate
    }
}
print(String(decoding: try JSONSerialization.data(withJSONObject: summary, options: [.sortedKeys]), as: UTF8.self))
