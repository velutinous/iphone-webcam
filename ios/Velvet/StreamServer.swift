import Foundation
import Network
import UIKit

/// TCP server advertised over Bonjour. Serves one receiver at a time.
///
/// Wire format (iPhone -> PC), repeated:
///   UInt32 big-endian length (of type + payload) | UInt8 type | payload
///   type 1: H.264 Annex B access unit
///   type 2: face detections: UInt8 count, then count x (x, y, w, h) little-endian Float32,
///           normalized to the video frame, origin top-left
///   type 3: outline of the people in the next type 1 message, only while asked for (see PersonOutline)
///   type 4: sound of the microphone, 48 kHz mono signed 16-bit little-endian, only while asked for;
///           empty = the user didn't allow the microphone
/// PC -> iPhone: 'K' requests a keyframe; 'F' + UInt16 BE width + UInt16 BE height + UInt8 fps
/// selects the capture/stream format; 'Q' + 6 bytes sets the picture settings (see PictureSettings);
/// 'B' + (0x80 | 0...100) sets the background blur, 0 = off; 'D' + (0x80 | 0...101) sets the focus,
/// 0 = automatic, 1...101 = near...far; 'T' + 2 x (0x80 | 0...100) focuses once on that point (x, y in %);
/// 'M' + (0x80 | 0...1) turns the outlines (type 3) off or on; 'A' + (0x80 | 0...1) the microphone (type 4).
final class StreamServer {
    static let port: NWEndpoint.Port = 5005
    static let serviceType = "_velvetcam._tcp"

    var onStatusChange: ((String) -> Void)?
    var onClientChange: ((Bool) -> Void)?
    /// Called when the PC connects: true over the USB cable, false over Wi-Fi.
    var onLinkChange: ((Bool) -> Void)?
    var onKeyFrameRequested: (() -> Void)?
    /// Called on the server queue with (width, height, fps) requested by the PC.
    var onFormatRequested: ((Int, Int, Int) -> Void)?
    /// Called on the server queue with the picture settings chosen on the PC.
    var onPictureRequested: ((PictureSettings) -> Void)?
    /// Called on the server queue with the background blur chosen on the PC, 0 (off)...100.
    var onBlurRequested: ((Int) -> Void)?
    /// Called on the server queue when the PC starts or stops needing the outline of the people.
    var onOutlineRequested: ((Bool) -> Void)?
    /// Called on the server queue when the PC starts or stops using the microphone.
    var onMicrophoneRequested: ((Bool) -> Void)?
    /// Called on the server queue with the manual focus, 0 (near)...100 (far); nil = automatic.
    var onFocusRequested: ((Int?) -> Void)?
    /// Called on the server queue with the point to focus on, 0...1 from the top left of the video frame.
    var onFocusPointRequested: ((Double, Double) -> Void)?

    private let queue = DispatchQueue(label: "stream.server")
    private var listener: NWListener?
    private var connection: NWConnection?
    private var commandBuffer = Data()
    private var inFlight = 0
    private var waitingForKeyFrame = true
    private let maxInFlight = 4
    private var audioInFlight = 0
    private let maxAudioInFlight = 10 // about 0.2 seconds

    func start() {
        queue.async { self.startListener() }
    }

    func stop() {
        queue.async {
            self.connection?.cancel()
            self.connection = nil
            self.listener?.cancel()
            self.listener = nil
        }
    }

    private func startListener() {
        guard listener == nil else { return }
        do {
            let tcp = NWProtocolTCP.Options()
            tcp.noDelay = true
            let parameters = NWParameters(tls: nil, tcp: tcp)
            parameters.allowLocalEndpointReuse = true
            parameters.includePeerToPeer = false

            let listener = try NWListener(using: parameters, on: Self.port)
            listener.service = NWListener.Service(name: UIDevice.current.name, type: Self.serviceType)
            listener.newConnectionHandler = { [weak self] connection in
                self?.accept(connection)
            }
            listener.stateUpdateHandler = { [weak self] state in
                guard let self else { return }
                switch state {
                case .ready:
                    self.onStatusChange?("Waiting for your PC")
                case .failed(let error):
                    self.onStatusChange?("Server error: \(error.localizedDescription). Restarting…")
                    self.listener?.cancel()
                    self.listener = nil
                    self.queue.asyncAfter(deadline: .now() + 1) { self.startListener() }
                default:
                    break
                }
            }
            self.listener = listener
            listener.start(queue: queue)
        } catch {
            onStatusChange?("Could not start server: \(error.localizedDescription)")
            queue.asyncAfter(deadline: .now() + 2) { self.startListener() }
        }
    }

    /// Connections over the USB cable are handed over by iOS itself, so they come from this device.
    private static func isCable(_ endpoint: NWEndpoint) -> Bool {
        guard case .hostPort(let host, _) = endpoint else { return false }
        switch host {
        case .ipv4(let address): return address.isLoopback
        case .ipv6(let address): return address.isLoopback || address.asIPv4?.isLoopback == true
        default: return false
        }
    }

    private func accept(_ newConnection: NWConnection) {
        connection?.cancel()
        connection = newConnection
        commandBuffer.removeAll()
        inFlight = 0
        audioInFlight = 0
        waitingForKeyFrame = true

        newConnection.stateUpdateHandler = { [weak self, weak newConnection] state in
            guard let self, let newConnection else { return }
            switch state {
            case .ready:
                self.onLinkChange?(Self.isCable(newConnection.endpoint))
                self.onStatusChange?("Connected to your PC")
                self.onClientChange?(true)
                self.onKeyFrameRequested?()
            case .failed, .cancelled:
                if self.connection === newConnection {
                    self.connection = nil
                    self.onClientChange?(false)
                    self.onStatusChange?("Waiting for your PC")
                }
            default:
                break
            }
        }
        newConnection.start(queue: queue)
        receive(on: newConnection)
    }

    private func receive(on connection: NWConnection) {
        connection.receive(minimumIncompleteLength: 1, maximumLength: 256) { [weak self] data, _, isComplete, error in
            guard let self else { return }
            if let data, connection === self.connection {
                self.commandBuffer.append(data)
                self.processCommands()
            }
            if isComplete || error != nil {
                connection.cancel()
                return
            }
            self.receive(on: connection)
        }
    }

    /// Commands from the PC: 'K' = keyframe, 'F' + UInt16 BE width + UInt16 BE height + UInt8 fps = format,
    /// 'Q' + PictureSettings payload = picture settings, 'B' + (0x80 | 0...100) = background blur.
    private func processCommands() {
        while let first = commandBuffer.first {
            if first == UInt8(ascii: "K") {
                commandBuffer.removeFirst()
                onKeyFrameRequested?()
            } else if first == UInt8(ascii: "F") {
                guard commandBuffer.count >= 6 else { return }
                let bytes = [UInt8](commandBuffer.prefix(6))
                commandBuffer.removeFirst(6)
                let width = Int(bytes[1]) << 8 | Int(bytes[2])
                let height = Int(bytes[3]) << 8 | Int(bytes[4])
                onFormatRequested?(width, height, Int(bytes[5]))
            } else if first == UInt8(ascii: "Q") {
                let length = 1 + PictureSettings.payloadLength
                guard commandBuffer.count >= length else { return }
                let payload = [UInt8](commandBuffer.prefix(length).dropFirst())
                commandBuffer.removeFirst(length)
                if let picture = PictureSettings(payload: payload) {
                    onPictureRequested?(picture)
                }
            } else if first == UInt8(ascii: "B") {
                guard commandBuffer.count >= 2 else { return }
                let value = [UInt8](commandBuffer.prefix(2))[1]
                commandBuffer.removeFirst(2)
                if value & 0x80 != 0, value & 0x7F <= 100 {
                    onBlurRequested?(Int(value & 0x7F))
                }
            } else if first == UInt8(ascii: "M") {
                guard commandBuffer.count >= 2 else { return }
                let value = [UInt8](commandBuffer.prefix(2))[1]
                commandBuffer.removeFirst(2)
                if value & 0x80 != 0, value & 0x7F <= 1 {
                    onOutlineRequested?(value & 0x7F == 1)
                }
            } else if first == UInt8(ascii: "A") {
                guard commandBuffer.count >= 2 else { return }
                let value = [UInt8](commandBuffer.prefix(2))[1]
                commandBuffer.removeFirst(2)
                if value & 0x80 != 0, value & 0x7F <= 1 {
                    onMicrophoneRequested?(value & 0x7F == 1)
                }
            } else if first == UInt8(ascii: "D") {
                guard commandBuffer.count >= 2 else { return }
                let value = [UInt8](commandBuffer.prefix(2))[1]
                commandBuffer.removeFirst(2)
                if value & 0x80 != 0, value & 0x7F <= 101 {
                    let position = Int(value & 0x7F)
                    onFocusRequested?(position == 0 ? nil : position - 1)
                }
            } else if first == UInt8(ascii: "T") {
                guard commandBuffer.count >= 3 else { return }
                let bytes = [UInt8](commandBuffer.prefix(3))
                commandBuffer.removeFirst(3)
                let x = bytes[1] & 0x7F, y = bytes[2] & 0x7F
                if bytes[1] & bytes[2] & 0x80 != 0, x <= 100, y <= 100 {
                    onFocusPointRequested?(Double(x) / 100, Double(y) / 100)
                }
            } else {
                commandBuffer.removeFirst()
            }
        }
    }

    /// Thread-safe. Drops frames (and waits for the next keyframe) when the network can't keep up.
    /// The outline goes out together with its frame, so the PC never pairs it with another one.
    func send(frame: Data, isKeyFrame: Bool, outline: Data?) {
        queue.async {
            guard let connection = self.connection, case .ready = connection.state else { return }
            if self.waitingForKeyFrame && !isKeyFrame { return }
            if self.inFlight >= self.maxInFlight {
                self.waitingForKeyFrame = true
                self.onKeyFrameRequested?()
                return
            }
            self.waitingForKeyFrame = false

            self.inFlight += 1
            var content = outline.map { Self.message(type: 3, payload: $0) } ?? Data()
            content.append(Self.message(type: 1, payload: frame))
            connection.send(content: content, completion: .contentProcessed { [weak self] _ in
                self?.inFlight -= 1
            })
        }
    }

    /// Thread-safe. Sends face detections; small, so they are never dropped for bandwidth.
    func send(faces: [CGRect]) {
        var payload = Data(capacity: 1 + faces.count * 16)
        let count = min(faces.count, 8)
        payload.append(UInt8(count))
        for face in faces.prefix(count) {
            for value in [face.minX, face.minY, face.width, face.height] {
                withUnsafeBytes(of: Float32(value).bitPattern.littleEndian) { payload.append(contentsOf: $0) }
            }
        }
        queue.async {
            guard let connection = self.connection, case .ready = connection.state else { return }
            connection.send(content: Self.message(type: 2, payload: payload), completion: .idempotent)
        }
    }

    /// Thread-safe. Sound that can't go out in time is dropped, so the voice doesn't fall behind.
    func send(audio: Data) {
        queue.async {
            guard let connection = self.connection, case .ready = connection.state,
                  self.audioInFlight < self.maxAudioInFlight else { return }
            self.audioInFlight += 1
            connection.send(content: Self.message(type: 4, payload: audio), completion: .contentProcessed { [weak self, weak connection] _ in
                guard let self, let connection, connection === self.connection else { return }
                self.audioInFlight -= 1
            })
        }
    }

    private static func message(type: UInt8, payload: Data) -> Data {
        let length = UInt32(payload.count + 1)
        var message = Data(capacity: payload.count + 5)
        message.append(UInt8(truncatingIfNeeded: length >> 24))
        message.append(UInt8(truncatingIfNeeded: length >> 16))
        message.append(UInt8(truncatingIfNeeded: length >> 8))
        message.append(UInt8(truncatingIfNeeded: length))
        message.append(type)
        message.append(payload)
        return message
    }
}
