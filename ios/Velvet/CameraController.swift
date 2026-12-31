import AVFoundation
import Combine
import UIKit

/// Owns the capture session, encoder and server, and glues them together.
final class CameraController: NSObject, ObservableObject {
    @Published private(set) var status = "Starting…"
    @Published private(set) var isStreaming = false
    @Published private(set) var ipAddress = ""
    @Published private(set) var usingFrontCamera = false
    @Published private(set) var resolution = ""
    @Published private(set) var usesCable = false
    @Published private(set) var isBlurring = false
    /// The PC uses the outline of the people, for a background or the studio light.
    @Published private(set) var usesStudio = false
    @Published private(set) var usesMicrophone = false
    @Published private(set) var isHot = false
    @Published private(set) var cameraDenied = false

    let session = AVCaptureSession()

    /// Capture format; chosen by the PC app (default until it connects: 1080p at 30 fps).
    private struct Format: Equatable {
        var width: Int32
        var height: Int32
        var fps: Int
    }

    private let sessionQueue = DispatchQueue(label: "camera.session")
    private let videoQueue = DispatchQueue(label: "camera.video")
    private let videoOutput = AVCaptureVideoDataOutput()
    private let audioQueue = DispatchQueue(label: "camera.audio")
    private let audioOutput = AVCaptureAudioDataOutput()
    private let microphoneFormat = MicrophoneFormat()
    /// In the session only while the PC uses the microphone. Only used on the session queue.
    private var audioInput: AVCaptureDeviceInput?
    /// The PC asked for the microphone. Only used on the session queue.
    private var microphoneWanted = false
    private let encoder = H264Encoder(fps: 30)
    private let faceDetector = FaceDetector()
    private let server = StreamServer()
    private let clientLock = NSLock()
    private var clientConnected = false
    /// Background blur from the PC app, 0 (off)...100. Guarded by clientLock.
    private var blurStrength = 0
    private let backgroundBlur = BackgroundBlur()
    /// The PC puts another background behind the people, or light on them, and needs their outline. Guarded by clientLock.
    private var sendsOutline = false
    private let personOutline = PersonOutline()
    private let personFinder = PersonFinder()
    /// Until the PC has said whether to blur, no picture is sent: it could show a room that should be
    /// hidden. The time limit is for PC apps that never say. Guarded by clientLock.
    private var backgroundKnown = false
    private var connectedAt = Date.distantPast
    private var configured = false
    private var orientation: AVCaptureVideoOrientation = .landscapeRight
    private var requestedFormat = Format(width: 1920, height: 1080, fps: 30)
    private var currentDevice: AVCaptureDevice?
    /// Picture settings from the PC app. Only used on the session queue.
    private var picture = PictureSettings()
    /// Manual focus from the PC app, 0 (near)...100 (far); nil = automatic. Only used on the session queue.
    private var focusDistance: Int?
    /// Cancels a pending exposure/focus lock when the settings change again.
    private var lockGeneration = 0

    override init() {
        super.init()
        encoder.onEncodedFrame = { [weak self] data, isKeyFrame, outline in
            self?.server.send(frame: data, isKeyFrame: isKeyFrame, outline: outline)
        }
        encoder.onResolutionChange = { [weak self] width, height, fps in
            DispatchQueue.main.async { self?.resolution = "\(width)×\(height) @ \(fps) fps" }
        }
        // Face positions let the PC app auto-frame and retouch; detection runs only while streaming.
        faceDetector.onFaces = { [weak self] faces in
            self?.server.send(faces: faces)
        }
        server.onKeyFrameRequested = { [weak self] in
            self?.encoder.requestKeyFrame()
        }
        server.onFormatRequested = { [weak self] width, height, fps in
            self?.setFormat(width: width, height: height, fps: fps)
        }
        server.onPictureRequested = { [weak self] picture in
            self?.setPicture(picture)
        }
        server.onBlurRequested = { [weak self] strength in
            guard let self else { return }
            self.clientLock.lock()
            self.blurStrength = strength
            self.backgroundKnown = true
            self.clientLock.unlock()
            DispatchQueue.main.async { self.isBlurring = strength > 0 }
        }
        server.onOutlineRequested = { [weak self] wanted in
            guard let self else { return }
            self.clientLock.lock()
            self.sendsOutline = wanted
            self.clientLock.unlock()
            DispatchQueue.main.async { self.usesStudio = wanted }
        }
        server.onMicrophoneRequested = { [weak self] wanted in
            self?.setMicrophone(wanted)
        }
        server.onFocusRequested = { [weak self] distance in
            self?.setFocus(distance: distance)
        }
        server.onFocusPointRequested = { [weak self] x, y in
            self?.focus(x: x, y: y)
        }
        server.onLinkChange = { [weak self] cable in
            DispatchQueue.main.async { self?.usesCable = cable }
        }
        server.onStatusChange = { [weak self] text in
            DispatchQueue.main.async { self?.status = text }
        }
        server.onClientChange = { [weak self] connected in
            guard let self else { return }
            self.clientLock.lock()
            self.clientConnected = connected
            self.sendsOutline = false // the PC asks again on every connection
            self.backgroundKnown = false
            self.connectedAt = Date()
            self.clientLock.unlock()
            self.setMicrophone(false) // the PC asks again on every connection
            DispatchQueue.main.async {
                self.isStreaming = connected
                self.usesStudio = false
            }
        }
        updateThermalState()
        NotificationCenter.default.addObserver(
            self, selector: #selector(thermalStateChanged), name: ProcessInfo.thermalStateDidChangeNotification, object: nil)
    }

    /// Posted on any queue.
    @objc private func thermalStateChanged() {
        DispatchQueue.main.async { self.updateThermalState() }
    }

    private func updateThermalState() {
        let state = ProcessInfo.processInfo.thermalState
        isHot = state == .serious || state == .critical
    }

    func start() {
        ipAddress = NetworkInfo.wifiIPv4Address() ?? "not on Wi-Fi"
        server.start()

        AVCaptureDevice.requestAccess(for: .video) { [weak self] granted in
            guard let self else { return }
            DispatchQueue.main.async { self.cameraDenied = !granted }
            guard granted else {
                DispatchQueue.main.async { self.status = "No camera access" }
                return
            }
            self.sessionQueue.async {
                if !self.configured {
                    self.configureSession()
                    if AVCaptureDevice.authorizationStatus(for: .audio) == .authorized {
                        self.applyMicrophone() // the PC may have asked already
                    }
                }
                if !self.session.isRunning {
                    self.session.startRunning()
                }
            }
        }
    }

    func stop() {
        sessionQueue.async {
            if self.session.isRunning {
                self.session.stopRunning()
            }
        }
    }

    func refreshNetworkInfo() {
        ipAddress = NetworkInfo.wifiIPv4Address() ?? "not on Wi-Fi"
    }

    func switchCamera() {
        sessionQueue.async {
            let front = !self.usingFrontCamera
            self.session.beginConfiguration()
            if self.configureInput(front: front) {
                DispatchQueue.main.async { self.usingFrontCamera = front }
            }
            self.applyOrientation()
            self.session.commitConfiguration()
            self.encoder.requestKeyFrame()
        }
    }

    /// Keeps the streamed image upright for the way the phone is held (either landscape direction).
    func updateOrientation(_ interfaceOrientation: UIInterfaceOrientation) {
        let newOrientation: AVCaptureVideoOrientation
        switch interfaceOrientation {
        case .landscapeLeft: newOrientation = .landscapeLeft
        case .landscapeRight: newOrientation = .landscapeRight
        default: return
        }
        sessionQueue.async {
            self.orientation = newOrientation
            self.applyOrientation()
        }
    }

    /// Switches capture to the format requested by the PC (or the closest one this camera supports).
    func setFormat(width: Int, height: Int, fps: Int) {
        guard width >= 320, height >= 240, (1...120).contains(fps) else { return }
        sessionQueue.async {
            let format = Format(width: Int32(width), height: Int32(height), fps: fps)
            guard format != self.requestedFormat else { return }
            self.requestedFormat = format
            guard self.configured, let device = self.currentDevice else { return }
            self.session.beginConfiguration()
            self.applyFormat(to: device)
            self.applyOrientation()
            self.session.commitConfiguration()
            self.applyPicture(to: device)
            self.encoder.requestKeyFrame()
        }
    }

    /// Starts or stops recording. iOS asks the user the first time.
    private func setMicrophone(_ wanted: Bool) {
        sessionQueue.async {
            self.microphoneWanted = wanted
            guard wanted else {
                self.applyMicrophone()
                return
            }
            AVCaptureDevice.requestAccess(for: .audio) { granted in
                self.sessionQueue.async {
                    guard self.microphoneWanted else { return } // the PC changed its mind meanwhile
                    if granted {
                        self.applyMicrophone()
                    } else {
                        self.microphoneWanted = false
                        self.server.send(audio: Data())
                    }
                }
            }
        }
    }

    /// Adds the microphone to the session, or takes it out. Must be called on the session queue.
    private func applyMicrophone() {
        guard configured, microphoneWanted != (audioInput != nil) else { return }
        session.beginConfiguration()
        if microphoneWanted {
            if let device = AVCaptureDevice.default(for: .audio), let input = try? AVCaptureDeviceInput(device: device),
               session.canAddInput(input) {
                session.addInput(input)
                audioInput = input
                audioOutput.setSampleBufferDelegate(self, queue: audioQueue)
                if session.canAddOutput(audioOutput) {
                    session.addOutput(audioOutput)
                }
            }
        } else if let input = audioInput {
            if session.outputs.contains(audioOutput) { session.removeOutput(audioOutput) }
            session.removeInput(input)
            audioInput = nil
        }
        session.commitConfiguration()
        encoder.requestKeyFrame()
        let used = audioInput != nil
        DispatchQueue.main.async { self.usesMicrophone = used }
    }

    /// Applies the picture settings chosen on the PC.
    func setPicture(_ newPicture: PictureSettings) {
        sessionQueue.async {
            let old = self.picture
            guard newPicture != old else { return }
            self.picture = newPicture
            self.encoder.setBitsPerPixel(newPicture.quality.bitsPerPixel)
            guard self.configured, let device = self.currentDevice else { return }

            if newPicture.lens != old.lens, device.position == .back {
                self.session.beginConfiguration()
                _ = self.configureInput(front: false)
                self.applyOrientation()
                self.session.commitConfiguration()
                self.encoder.requestKeyFrame()
            } else {
                self.applyPicture(
                    to: device,
                    exposure: newPicture.brightness != old.brightness || newPicture.lockBrightness != old.lockBrightness,
                    focus: newPicture.lockFocus != old.lockFocus)
            }
        }
    }

    /// Sets the focus by hand, 0 (near)...100 (far), or hands it back to the iPhone (nil).
    func setFocus(distance: Int?) {
        sessionQueue.async {
            guard distance != self.focusDistance else { return }
            self.focusDistance = distance
            guard self.configured, let device = self.currentDevice else { return }
            self.applyPicture(to: device, exposure: false)
        }
    }

    /// Focuses once on a point of the video frame (0...1 from the top left) and keeps that focus.
    func focus(x: Double, y: Double) {
        sessionQueue.async {
            guard self.configured, let device = self.currentDevice,
                  device.isFocusPointOfInterestSupported, device.isFocusModeSupported(.autoFocus),
                  (try? device.lockForConfiguration()) != nil else { return }
            // Points of interest are relative to the sensor, which is upright in landscape right
            // for the back cameras and in landscape left for the front camera.
            let upright: AVCaptureVideoOrientation = device.position == .front ? .landscapeLeft : .landscapeRight
            self.setFaceDrivenFocus(false, on: device) // or a face would win over the chosen point
            device.focusPointOfInterest = self.orientation == upright ? CGPoint(x: x, y: y) : CGPoint(x: 1 - x, y: 1 - y)
            device.focusMode = .autoFocus
            device.unlockForConfiguration()
            self.scheduleLocks(on: device)
        }
    }

    /// The device must be locked for configuration.
    private func setFaceDrivenFocus(_ automatic: Bool, on device: AVCaptureDevice) {
        guard #available(iOS 15.4, *) else { return }
        device.automaticallyAdjustsFaceDrivenAutoFocusEnabled = automatic
        if !automatic { device.isFaceDrivenAutoFocusEnabled = false }
    }

    /// Sets exposure, colour and focus. Locks are applied after a moment, once the automatic
    /// exposure and focus have settled on the new values. Must be called on the session queue.
    private func applyPicture(to device: AVCaptureDevice, exposure: Bool = true, focus: Bool = true) {
        let picture = self.picture
        do {
            try device.lockForConfiguration()
            if let temperature = picture.temperature, device.isLockingWhiteBalanceWithCustomDeviceGainsSupported {
                let values = AVCaptureDevice.WhiteBalanceTemperatureAndTintValues(temperature: temperature, tint: 0)
                var gains = device.deviceWhiteBalanceGains(for: values)
                // Gains outside this range raise an exception.
                let limit = device.maxWhiteBalanceGain
                gains.redGain = min(max(gains.redGain, 1), limit)
                gains.greenGain = min(max(gains.greenGain, 1), limit)
                gains.blueGain = min(max(gains.blueGain, 1), limit)
                device.setWhiteBalanceModeLocked(with: gains, completionHandler: nil)
            } else if device.isWhiteBalanceModeSupported(.continuousAutoWhiteBalance) {
                device.whiteBalanceMode = .continuousAutoWhiteBalance
            }
            if exposure, device.isExposureModeSupported(.continuousAutoExposure) {
                device.exposureMode = .continuousAutoExposure
                let bias = min(max(picture.exposureBias, device.minExposureTargetBias), device.maxExposureTargetBias)
                device.setExposureTargetBias(bias, completionHandler: nil)
            }
            if focus, let distance = focusDistance, device.isLockingFocusWithCustomLensPositionSupported {
                device.setFocusModeLocked(lensPosition: Float(distance) / 100, completionHandler: nil)
            } else if focus, device.isFocusModeSupported(.continuousAutoFocus) {
                setFaceDrivenFocus(true, on: device)
                if device.isFocusPointOfInterestSupported {
                    device.focusPointOfInterest = CGPoint(x: 0.5, y: 0.5)
                }
                device.focusMode = .continuousAutoFocus
            }
            device.unlockForConfiguration()
        } catch {
            print("Could not apply picture settings: \(error)")
        }

        scheduleLocks(on: device)
    }

    /// Locks exposure and focus, if wanted, once they have settled. Must be called on the session queue.
    private func scheduleLocks(on device: AVCaptureDevice) {
        let picture = self.picture
        lockGeneration += 1
        guard picture.lockBrightness || picture.lockFocus else { return }
        let generation = lockGeneration
        sessionQueue.asyncAfter(deadline: .now() + 1.5) { [weak self] in
            guard let self, generation == self.lockGeneration, device === self.currentDevice,
                  (try? device.lockForConfiguration()) != nil else { return }
            if picture.lockBrightness, device.isExposureModeSupported(.locked) {
                device.exposureMode = .locked
            }
            if picture.lockFocus, self.focusDistance == nil, device.isFocusModeSupported(.locked) {
                device.focusMode = .locked
            }
            device.unlockForConfiguration()
        }
    }

    /// The chosen lens, or the main one if this iPhone doesn't have it (or for the front camera).
    private func captureDevice(front: Bool) -> AVCaptureDevice? {
        if !front {
            let type: AVCaptureDevice.DeviceType?
            switch picture.lens {
            case .main: type = nil
            case .ultraWide: type = .builtInUltraWideCamera
            case .telephoto: type = .builtInTelephotoCamera
            }
            if let type, let device = AVCaptureDevice.default(type, for: .video, position: .back) {
                return device
            }
        }
        return AVCaptureDevice.default(.builtInWideAngleCamera, for: .video, position: front ? .front : .back)
    }

    private func configureSession() {
        session.beginConfiguration()
        defer { session.commitConfiguration() }

        guard configureInput(front: false) else {
            DispatchQueue.main.async { self.status = "No camera available" }
            return
        }

        videoOutput.videoSettings = [
            kCVPixelBufferPixelFormatTypeKey as String: kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange
        ]
        videoOutput.alwaysDiscardsLateVideoFrames = true
        videoOutput.setSampleBufferDelegate(self, queue: videoQueue)
        if session.canAddOutput(videoOutput) {
            session.addOutput(videoOutput)
        }
        applyOrientation()
        configured = true
    }

    private func configureInput(front: Bool) -> Bool {
        guard let device = captureDevice(front: front),
              let input = try? AVCaptureDeviceInput(device: device) else {
            return false
        }
        for existing in session.inputs where existing !== audioInput {
            session.removeInput(existing)
        }
        // Reset to a preset every camera supports so the new input can always be added.
        session.sessionPreset = .high
        guard session.canAddInput(input) else { return false }
        session.addInput(input)
        currentDevice = device
        applyFormat(to: device)
        applyPicture(to: device)
        return true
    }

    /// Picks the device format closest to the requested size and frame rate and makes it active.
    /// Must be called on the session queue inside begin/commitConfiguration.
    private func applyFormat(to device: AVCaptureDevice) {
        let wanted = requestedFormat
        func dimensions(_ format: AVCaptureDevice.Format) -> CMVideoDimensions {
            CMVideoFormatDescriptionGetDimensions(format.formatDescription)
        }
        func maxRate(_ format: AVCaptureDevice.Format) -> Double {
            format.videoSupportedFrameRateRanges.map(\.maxFrameRate).max() ?? 0
        }
        // 8-bit 4:2:0 formats (no HDR/10-bit), 16:9 only.
        let candidates = device.formats.filter { format in
            let subtype = CMFormatDescriptionGetMediaSubType(format.formatDescription)
            let size = dimensions(format)
            return (subtype == kCVPixelFormatType_420YpCbCr8BiPlanarVideoRange ||
                    subtype == kCVPixelFormatType_420YpCbCr8BiPlanarFullRange) &&
                size.width * 9 == size.height * 16
        }
        // Prefer: the exact size at the wanted rate > the exact size at any rate >
        // the largest smaller size that reaches the wanted rate > the largest smaller size.
        let exact = candidates.filter { dimensions($0).width == wanted.width && dimensions($0).height == wanted.height }
        let smaller = candidates.filter { dimensions($0).height < wanted.height }
            .sorted { dimensions($0).height > dimensions($1).height }
        let choice = exact.first { maxRate($0) >= Double(wanted.fps) }
            ?? exact.max { maxRate($0) < maxRate($1) }
            ?? smaller.first { maxRate($0) >= Double(wanted.fps) }
            ?? smaller.first

        var fps = wanted.fps
        do {
            try device.lockForConfiguration()
            if let choice {
                device.activeFormat = choice // switches the session preset to .inputPriority
                fps = min(wanted.fps, Int(maxRate(choice)))
            } else if session.canSetSessionPreset(.hd1920x1080) {
                session.sessionPreset = .hd1920x1080
                fps = min(wanted.fps, Int(maxRate(device.activeFormat)))
            }
            let frameDuration = CMTime(value: 1, timescale: CMTimeScale(max(fps, 1)))
            let supported = device.activeFormat.videoSupportedFrameRateRanges.contains {
                $0.minFrameDuration <= frameDuration && frameDuration <= $0.maxFrameDuration
            }
            if supported {
                device.activeVideoMinFrameDuration = frameDuration
                device.activeVideoMaxFrameDuration = frameDuration
            }
            device.unlockForConfiguration()
        } catch {
            print("Could not configure device: \(error)")
        }
        encoder.setFrameRate(max(fps, 1))
    }

    private func applyOrientation() {
        guard let connection = videoOutput.connection(with: .video) else { return }
        if connection.isVideoOrientationSupported {
            connection.videoOrientation = orientation
        }
        if connection.isVideoStabilizationSupported {
            connection.preferredVideoStabilizationMode = .off // stabilization adds latency
        }
    }
}

extension CameraController: AVCaptureVideoDataOutputSampleBufferDelegate, AVCaptureAudioDataOutputSampleBufferDelegate {
    func captureOutput(_ output: AVCaptureOutput, didOutput sampleBuffer: CMSampleBuffer, from connection: AVCaptureConnection) {
        if output === audioOutput {
            if let sound = microphoneFormat.convert(sampleBuffer) { server.send(audio: sound) }
            return
        }
        clientLock.lock()
        let shouldEncode = clientConnected && (backgroundKnown || Date().timeIntervalSince(connectedAt) > 1)
        let blur = blurStrength
        let sendsOutline = self.sendsOutline
        clientLock.unlock()
        guard shouldEncode, let pixelBuffer = CMSampleBufferGetImageBuffer(sampleBuffer) else { return }
        faceDetector.process(pixelBuffer)
        let mask = sendsOutline || blur > 0 ? personFinder.find(in: pixelBuffer) : nil
        let outline = sendsOutline ? personOutline.payload(mask: mask, blurred: blur > 0) : nil
        var frame = pixelBuffer
        if blur > 0 {
            // Never fall back to the sharp frame: the user expects the room to be hidden.
            guard let mask, let blurred = backgroundBlur.apply(to: pixelBuffer, mask: mask, strength: blur) else { return }
            frame = blurred
        }
        encoder.encode(frame, at: CMSampleBufferGetPresentationTimeStamp(sampleBuffer), outline: outline)
    }
}
