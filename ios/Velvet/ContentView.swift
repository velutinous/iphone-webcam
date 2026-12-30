import AVFoundation
import SwiftUI

extension Color {
    static let velvet = Color(red: 0x4B / 255, green: 0x15 / 255, blue: 0x28 / 255)
    static let velvetAccent = Color(red: 0xF0 / 255, green: 0x99 / 255, blue: 0x7B / 255)
}

struct ContentView: View {
    @EnvironmentObject private var camera: CameraController
    @Environment(\.scenePhase) private var scenePhase
    @State private var showHelp = false
    @State private var dimmed = false
    @State private var brightnessBeforeDimming: CGFloat?

    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()

            CameraPreview(session: camera.session, paused: dimmed) { orientation in
                camera.updateOrientation(orientation)
            }
            .ignoresSafeArea()

            VStack(spacing: 0) {
                HStack(alignment: .top) {
                    StatusCard()
                    Spacer()
                    HStack(spacing: 10) {
                        RoundButton(symbol: "questionmark", label: "Help") { showHelp = true }
                        RoundButton(symbol: "moon.fill", label: "Dim the screen") { dim() }
                        RoundButton(symbol: "arrow.triangle.2.circlepath.camera",
                                    label: camera.usingFrontCamera ? "Use back camera" : "Use front camera") {
                            camera.switchCamera()
                        }
                    }
                }
                Spacer()
                if camera.cameraDenied {
                    CameraDeniedCard()
                } else if camera.isHot {
                    Notice(symbol: "thermometer.high",
                           text: "Your iPhone is getting hot. Dim the screen, or choose 1080p or 30 fps in Velvet on your PC.")
                } else if !camera.isStreaming {
                    ConnectCard(showHelp: $showHelp)
                }
            }
            .padding()

            if dimmed {
                DimmedView(isStreaming: camera.isStreaming)
                    .onTapGesture { wake() }
                    .accessibilityAddTraits(.isButton)
                    .accessibilityLabel("Screen dimmed")
                    .accessibilityHint("Double-tap to wake the screen")
            }
        }
        .animation(.easeInOut(duration: 0.2), value: dimmed)
        .animation(.easeInOut(duration: 0.25), value: camera.isStreaming)
        .statusBarHidden()
        .persistentSystemOverlays(.hidden)
        .sheet(isPresented: $showHelp) { HelpView() }
        .onAppear {
            UIApplication.shared.isIdleTimerDisabled = true
            camera.start()
        }
        .onChange(of: scenePhase) { phase in
            // Never leave the phone dark after leaving the app.
            if phase != .active { wake() }
        }
    }

    private func dim() {
        brightnessBeforeDimming = UIScreen.main.brightness
        UIScreen.main.brightness = 0
        dimmed = true
    }

    private func wake() {
        if let brightness = brightnessBeforeDimming {
            UIScreen.main.brightness = brightness
        }
        brightnessBeforeDimming = nil
        dimmed = false
    }
}

/// Logo, connection and picture size.
private struct StatusCard: View {
    @EnvironmentObject private var camera: CameraController

    var body: some View {
        HStack(alignment: .top, spacing: 12) {
            Image("Logo")
                .resizable()
                .frame(width: 40, height: 40)
                .accessibilityHidden(true)
            VStack(alignment: .leading, spacing: 3) {
                HStack(spacing: 6) {
                    Text("Velvet").font(.headline)
                    if camera.isStreaming {
                        Text("LIVE")
                            .font(.caption2.bold())
                            .padding(.horizontal, 6)
                            .padding(.vertical, 2)
                            .background(Color.red, in: Capsule())
                    }
                }
                Text(camera.status).font(.footnote)
                if camera.isStreaming {
                    HStack(spacing: 8) {
                        Label(camera.usesCable ? "Cable" : "Wi-Fi", systemImage: camera.usesCable ? "cable.connector" : "wifi")
                        if !camera.resolution.isEmpty { Text(camera.resolution) }
                        if camera.isBlurring { Label("Blur", systemImage: "person.crop.rectangle") }
                        if camera.usesMicrophone { Label("Mic", systemImage: "mic.fill") }
                        if camera.usesStudio { Label("Studio", systemImage: "wand.and.stars") }
                    }
                    .font(.caption)
                    .foregroundStyle(.white.opacity(0.8))
                }
            }
        }
        .foregroundStyle(.white)
        .padding(12)
        .background(.black.opacity(0.6), in: RoundedRectangle(cornerRadius: 16))
        .accessibilityElement(children: .combine)
    }
}

private struct RoundButton: View {
    let symbol: String
    let label: String
    let action: () -> Void

    var body: some View {
        Button(action: action) {
            Image(systemName: symbol)
                .font(.title3)
                .frame(width: 48, height: 48)
                .background(.black.opacity(0.6), in: Circle())
                .foregroundStyle(.white)
        }
        .accessibilityLabel(label)
    }
}

/// What to do on the PC, shown until it connects.
private struct ConnectCard: View {
    @EnvironmentObject private var camera: CameraController
    @Binding var showHelp: Bool

    var body: some View {
        HStack(alignment: .center, spacing: 16) {
            VStack(alignment: .leading, spacing: 6) {
                Text("Ready to connect").font(.headline)
                Text("Open Velvet on your PC and pick this iPhone. With a cable, pick “iPhone on the cable”.")
                    .font(.subheadline)
                    .fixedSize(horizontal: false, vertical: true)
                Text("Address: \(camera.ipAddress)")
                    .font(.footnote.monospaced())
                    .foregroundStyle(.white.opacity(0.75))
            }
            Spacer(minLength: 0)
            Button("How to connect") { showHelp = true }
                .font(.subheadline.bold())
                .padding(.horizontal, 16)
                .padding(.vertical, 12)
                .background(Color.velvetAccent, in: Capsule())
                .foregroundStyle(Color.velvet)
        }
        .foregroundStyle(.white)
        .padding(16)
        .frame(maxWidth: 620)
        .background(Color.velvet.opacity(0.92), in: RoundedRectangle(cornerRadius: 20))
    }
}

private struct CameraDeniedCard: View {
    var body: some View {
        HStack(spacing: 16) {
            VStack(alignment: .leading, spacing: 6) {
                Text("Velvet needs the camera").font(.headline)
                Text("Turn on Camera for Velvet in Settings, then come back.").font(.subheadline)
            }
            Spacer(minLength: 0)
            Button("Open Settings") {
                if let url = URL(string: UIApplication.openSettingsURLString) {
                    UIApplication.shared.open(url)
                }
            }
            .font(.subheadline.bold())
            .padding(.horizontal, 16)
            .padding(.vertical, 12)
            .background(Color.velvetAccent, in: Capsule())
            .foregroundStyle(Color.velvet)
        }
        .foregroundStyle(.white)
        .padding(16)
        .frame(maxWidth: 620)
        .background(Color.velvet.opacity(0.92), in: RoundedRectangle(cornerRadius: 20))
    }
}

private struct Notice: View {
    let symbol: String
    let text: String

    var body: some View {
        Label(text, systemImage: symbol)
            .font(.subheadline)
            .foregroundStyle(.white)
            .padding(14)
            .frame(maxWidth: 620)
            .background(.black.opacity(0.7), in: RoundedRectangle(cornerRadius: 16))
    }
}

/// Black screen that keeps streaming, so the phone stays cooler and uses less battery.
private struct DimmedView: View {
    let isStreaming: Bool

    var body: some View {
        ZStack {
            Color.black.ignoresSafeArea()
            Text(isStreaming ? "Still streaming. Tap to wake the screen." : "Tap to wake the screen.")
                .font(.footnote)
                .foregroundStyle(.white.opacity(0.4))
        }
        .contentShape(Rectangle())
    }
}

/// Live camera preview that also reports the current interface orientation.
struct CameraPreview: UIViewRepresentable {
    let session: AVCaptureSession
    /// Stops drawing the preview; the stream to the PC continues.
    let paused: Bool
    let onOrientationChange: (UIInterfaceOrientation) -> Void

    func makeUIView(context: Context) -> PreviewView {
        let view = PreviewView()
        view.previewLayer.session = session
        view.previewLayer.videoGravity = .resizeAspect
        view.onOrientationChange = onOrientationChange
        return view
    }

    func updateUIView(_ uiView: PreviewView, context: Context) {
        uiView.onOrientationChange = onOrientationChange
        if let connection = uiView.previewLayer.connection, connection.isEnabled == paused {
            connection.isEnabled = !paused
        }
    }
}

final class PreviewView: UIView {
    var onOrientationChange: ((UIInterfaceOrientation) -> Void)?
    private var observer: NSObjectProtocol?

    override class var layerClass: AnyClass { AVCaptureVideoPreviewLayer.self }

    var previewLayer: AVCaptureVideoPreviewLayer {
        // swiftlint:disable:next force_cast
        layer as! AVCaptureVideoPreviewLayer
    }

    override init(frame: CGRect) {
        super.init(frame: frame)
        observer = NotificationCenter.default.addObserver(
            forName: .AVCaptureSessionDidStartRunning, object: nil, queue: .main
        ) { [weak self] _ in
            self?.setNeedsLayout()
        }
    }

    required init?(coder: NSCoder) {
        fatalError("init(coder:) has not been implemented")
    }

    deinit {
        if let observer {
            NotificationCenter.default.removeObserver(observer)
        }
    }

    override func layoutSubviews() {
        super.layoutSubviews()
        guard let orientation = window?.windowScene?.interfaceOrientation else { return }
        if let connection = previewLayer.connection, connection.isVideoOrientationSupported {
            switch orientation {
            case .landscapeLeft: connection.videoOrientation = .landscapeLeft
            case .landscapeRight: connection.videoOrientation = .landscapeRight
            default: break
            }
        }
        onOrientationChange?(orientation)
    }
}
