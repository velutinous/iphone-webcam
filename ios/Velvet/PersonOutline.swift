import Accelerate
import CoreVideo
import Foundation
import Vision

/// Finds the people in a frame with Vision's person segmentation. Used from the capture queue only.
final class PersonFinder {
    /// Kept between frames, so Vision can keep the outline steady.
    private var requestHandler = VNSequenceRequestHandler()
    private let request: VNGeneratePersonSegmentationRequest = {
        let request = VNGeneratePersonSegmentationRequest()
        request.qualityLevel = .balanced
        request.outputPixelFormat = kCVPixelFormatType_OneComponent8
        return request
    }()
    private var frameSize = (width: 0, height: 0)

    /// Returns a mask that covers the whole frame, 0 = background ... 255 = person, or nil if that failed.
    func find(in frame: CVPixelBuffer) -> CVPixelBuffer? {
        let size = (width: CVPixelBufferGetWidth(frame), height: CVPixelBufferGetHeight(frame))
        if size != frameSize {
            frameSize = size
            requestHandler = VNSequenceRequestHandler()
        }
        guard (try? requestHandler.perform([request], on: frame)) != nil else { return nil }
        return request.results?.first?.pixelBuffer
    }
}

/// Packs the outline of the people for the PC, which puts another background behind them or light on
/// them. Used from the capture queue only.
///
/// Payload: UInt8 flags (1 = the background of this frame is blurred) | UInt16 BE width | UInt16 BE height |
/// runs of (UInt8 length - 1, UInt8 value), row by row from the top left; value 0 = background ... 255 = person.
/// The outline covers the whole frame. Size 0 x 0 means that no outline could be made: a background
/// then covers everything.
final class PersonOutline {
    private static let longestSide = 512
    private var scaled: [UInt8] = []

    func payload(mask: CVPixelBuffer?, blurred: Bool) -> Data {
        let flags: UInt8 = blurred ? 1 : 0
        return mask.flatMap { pack($0, flags: flags) } ?? Data([flags, 0, 0, 0, 0])
    }

    private func pack(_ mask: CVPixelBuffer, flags: UInt8) -> Data? {
        guard CVPixelBufferLockBaseAddress(mask, .readOnly) == kCVReturnSuccess else { return nil }
        defer { CVPixelBufferUnlockBaseAddress(mask, .readOnly) }
        guard let base = CVPixelBufferGetBaseAddress(mask) else { return nil }
        let sourceWidth = CVPixelBufferGetWidth(mask), sourceHeight = CVPixelBufferGetHeight(mask)
        guard sourceWidth > 0, sourceHeight > 0 else { return nil }

        let scale = min(1, Double(Self.longestSide) / Double(max(sourceWidth, sourceHeight)))
        let width = max(1, Int(Double(sourceWidth) * scale)), height = max(1, Int(Double(sourceHeight) * scale))
        if scaled.count != width * height {
            scaled = [UInt8](repeating: 0, count: width * height)
        }

        var source = vImage_Buffer(data: base, height: vImagePixelCount(sourceHeight), width: vImagePixelCount(sourceWidth),
                                   rowBytes: CVPixelBufferGetBytesPerRow(mask))
        let error = scaled.withUnsafeMutableBytes { bytes -> vImage_Error in
            var target = vImage_Buffer(data: bytes.baseAddress, height: vImagePixelCount(height), width: vImagePixelCount(width), rowBytes: width)
            return vImageScale_Planar8(&source, &target, nil, vImage_Flags(kvImageNoFlags))
        }
        guard error == kvImageNoError else { return nil }

        var output = [UInt8]()
        output.reserveCapacity(32 * 1024)
        output.append(flags)
        output.append(UInt8(width >> 8))
        output.append(UInt8(width & 0xFF))
        output.append(UInt8(height >> 8))
        output.append(UInt8(height & 0xFF))
        scaled.withUnsafeBufferPointer { pixels in
            // Almost-nothing and almost-everything count as such, which makes long runs.
            func value(_ index: Int) -> UInt8 {
                let pixel = pixels[index]
                return pixel < 8 ? 0 : pixel > 247 ? 255 : pixel
            }
            var index = 0
            while index < pixels.count {
                let current = value(index)
                var length = 1
                while length < 256, index + length < pixels.count, value(index + length) == current { length += 1 }
                output.append(UInt8(length - 1))
                output.append(current)
                index += length
            }
        }
        return Data(output)
    }
}
