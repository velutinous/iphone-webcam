import CoreImage
import CoreImage.CIFilterBuiltins
import CoreVideo

/// Blurs everything behind the people in a frame, given where they are (see PersonFinder).
/// Used from the capture queue only.
final class BackgroundBlur {
    /// No colour management: the frame's own values are blurred and written back unchanged.
    private let context = CIContext(options: [.workingColorSpace: NSNull(), .cacheIntermediates: false])
    private var pool: CVPixelBufferPool?
    private var poolSize = CGSize.zero
    private var poolFormat: OSType = 0

    /// Returns the frame with its background blurred, or nil if that failed. `strength` is 1...100.
    func apply(to source: CVPixelBuffer, mask: CVPixelBuffer, strength: Int) -> CVPixelBuffer? {
        guard let output = makeBuffer(like: source) else { return nil }

        let frame = CIImage(cvPixelBuffer: source, options: [.colorSpace: NSNull()])
        let extent = frame.extent

        // Blurring a quarter-size copy looks the same and is many times faster at 4K.
        let scale: CGFloat = 0.25
        let radius = extent.height * scale * (0.004 + 0.036 * CGFloat(strength) / 100)
        let background = frame
            .transformed(by: CGAffineTransform(scaleX: scale, y: scale))
            .clampedToExtent()
            .applyingGaussianBlur(sigma: radius)
            .transformed(by: CGAffineTransform(scaleX: 1 / scale, y: 1 / scale))
            .cropped(to: extent)

        let maskImage = CIImage(cvPixelBuffer: mask, options: [.colorSpace: NSNull()])
        let fittedMask = maskImage.transformed(by: CGAffineTransform(
            scaleX: extent.width / maskImage.extent.width,
            y: extent.height / maskImage.extent.height))

        let blend = CIFilter.blendWithRedMask()
        blend.inputImage = frame
        blend.backgroundImage = background
        blend.maskImage = fittedMask
        guard let result = blend.outputImage else { return nil }

        CVBufferPropagateAttachments(source, output)
        context.render(result, to: output, bounds: extent, colorSpace: nil)
        return output
    }

    private func makeBuffer(like source: CVPixelBuffer) -> CVPixelBuffer? {
        let size = CGSize(width: CVPixelBufferGetWidth(source), height: CVPixelBufferGetHeight(source))
        let format = CVPixelBufferGetPixelFormatType(source)
        if pool == nil || size != poolSize || format != poolFormat {
            let attributes: [CFString: Any] = [
                kCVPixelBufferWidthKey: Int(size.width),
                kCVPixelBufferHeightKey: Int(size.height),
                kCVPixelBufferPixelFormatTypeKey: format,
                kCVPixelBufferIOSurfacePropertiesKey: [CFString: Any](),
                kCVPixelBufferMetalCompatibilityKey: true,
            ]
            pool = nil
            CVPixelBufferPoolCreate(nil, nil, attributes as CFDictionary, &pool)
            poolSize = size
            poolFormat = format
        }
        guard let pool else { return nil }
        var buffer: CVPixelBuffer?
        CVPixelBufferPoolCreatePixelBuffer(nil, pool, &buffer)
        return buffer
    }
}
