import Foundation

/// Picture settings chosen in the PC app. The defaults match a phone that never received any.
struct PictureSettings: Equatable {
    enum Quality: Int {
        case standard, high, maximum

        /// Average bits per pixel for the H.264 encoder.
        var bitsPerPixel: Double {
            switch self {
            case .standard: return 0.12
            case .high: return 0.24
            case .maximum: return 0.40
            }
        }
    }

    enum Lens: Int {
        case main, ultraWide, telephoto
    }

    /// Payload bytes after the 'Q' command byte.
    static let payloadLength = 6

    var quality = Quality.standard
    /// 0...100, 50 = neutral.
    var brightness = 50
    var lockBrightness = false
    /// 0 (cool)...100 (warm); nil = automatic.
    var warmth: Int?
    var lockFocus = false
    var lens = Lens.main

    init() {}

    /// Every byte is 0x80 | value: quality, brightness, lock brightness, warmth (0 = automatic,
    /// 1...101 = 0...100), lock focus, lens. Returns nil if anything is out of range.
    init?(payload: [UInt8]) {
        guard payload.count == Self.payloadLength, payload.allSatisfy({ $0 & 0x80 != 0 }) else { return nil }
        let values = payload.map { Int($0 & 0x7F) }
        guard let quality = Quality(rawValue: values[0]), values[1] <= 100, values[2] <= 1,
              values[3] <= 101, values[4] <= 1, let lens = Lens(rawValue: values[5]) else { return nil }
        self.quality = quality
        brightness = values[1]
        lockBrightness = values[2] == 1
        warmth = values[3] == 0 ? nil : values[3] - 1
        lockFocus = values[4] == 1
        self.lens = lens
    }

    /// Exposure compensation in EV: -2...+2.
    var exposureBias: Float { Float(brightness - 50) / 25 }

    /// White balance temperature in kelvin: 3000 (cool picture)...8000 (warm picture); nil = automatic.
    var temperature: Float? { warmth.map { 3000 + Float($0) * 50 } }
}
