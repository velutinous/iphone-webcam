import AVFoundation

/// Turns the microphone's sound into what the PC expects: 48 kHz, mono, signed 16-bit little-endian.
/// Only used on the audio queue.
final class MicrophoneFormat {
    private let target = AVAudioFormat(commonFormat: .pcmFormatInt16, sampleRate: 48_000, channels: 1, interleaved: true)!
    private var converter: AVAudioConverter?

    func convert(_ sampleBuffer: CMSampleBuffer) -> Data? {
        guard let description = CMSampleBufferGetFormatDescription(sampleBuffer) else { return nil }
        let source = AVAudioFormat(cmAudioFormatDescription: description)
        let frames = AVAudioFrameCount(CMSampleBufferGetNumSamples(sampleBuffer))
        guard frames > 0, let input = AVAudioPCMBuffer(pcmFormat: source, frameCapacity: frames) else { return nil }
        input.frameLength = frames
        guard CMSampleBufferCopyPCMDataIntoAudioBufferList(
            sampleBuffer, at: 0, frameCount: Int32(frames), into: input.mutableAudioBufferList) == noErr else { return nil }

        if converter?.inputFormat != source {
            converter = AVAudioConverter(from: source, to: target) // the format changes with the microphone in use
        }
        let capacity = AVAudioFrameCount(Double(frames) * target.sampleRate / source.sampleRate) + 64
        guard let converter, let output = AVAudioPCMBuffer(pcmFormat: target, frameCapacity: capacity) else { return nil }
        var used = false
        var error: NSError?
        let status = converter.convert(to: output, error: &error) { _, inputStatus in
            if used {
                inputStatus.pointee = .noDataNow // keeps the converter going for the next buffer
                return nil
            }
            used = true
            inputStatus.pointee = .haveData
            return input
        }
        guard status != .error, output.frameLength > 0, let samples = output.int16ChannelData else { return nil }
        return Data(bytes: samples[0], count: Int(output.frameLength) * 2)
    }
}
