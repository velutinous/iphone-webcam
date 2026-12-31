import SwiftUI

/// Setup steps and fixes for common problems.
struct HelpView: View {
    @Environment(\.dismiss) private var dismiss
    @EnvironmentObject private var camera: CameraController

    private static let guide = URL(string: "https://github.com/velutinous/iphone-webcam/blob/main/docs/GUIDE.md")!
    private static let support = URL(string: "mailto:dev@noface.cc?subject=Velvet%20for%20iPhone")!

    var body: some View {
        NavigationStack {
            List {
                Section("Connect with a cable (steadiest)") {
                    Step(1, "Plug this iPhone into your PC and tap Trust if it asks.")
                    Step(2, "Keep Velvet open on this iPhone.")
                    Step(3, "In Velvet on your PC, pick “iPhone on the cable”. iTunes has to be installed.")
                }
                Section("Connect over Wi-Fi") {
                    Step(1, "Put the iPhone and the PC on the same Wi-Fi.")
                    Step(2, "In Velvet on your PC, pick this iPhone from the list.")
                    Step(3, "Not in the list? Choose “Connect by IP address” and enter \(camera.ipAddress).")
                }
                Section("Use it in your apps") {
                    Text("Pick “Velvet” as the camera in Discord, Zoom, Teams, OBS or your browser.")
                    Text("Filters, looks, backgrounds, blur and picture settings are all in Velvet on your PC.")
                }
                Section("If something goes wrong") {
                    Fix("The PC can't find this iPhone",
                        "In Settings, Privacy & Security, Local Network, turn on Velvet. A VPN on either device can also get in the way.")
                    Fix("The picture stutters", "Use the cable, or choose 1080p in Velvet on your PC.")
                    Fix("The iPhone gets hot", "Tap the moon to dim the screen, take off the case, and use 30 fps.")
                    #if STORE
                    Fix("Velvet won't open any more",
                        "Test versions stop after 90 days. Open TestFlight and tap Update; your settings stay on the PC.")
                    #else
                    Fix("Velvet won't open any more",
                        "Apps installed with a free Apple ID stop after 7 days. Plug the iPhone into your PC and install Velvet again with iloader; your settings stay on the PC.")
                    #endif
                }
                Section {
                    Link("Full guide", destination: Self.guide)
                    Link("Email support: dev@noface.cc", destination: Self.support)
                } footer: {
                    Text("Velvet \(Self.version). Free and open source. Based on iphone-webcam by liamniou.")
                }
            }
            .navigationTitle("Help")
            .navigationBarTitleDisplayMode(.inline)
            .toolbar {
                ToolbarItem(placement: .confirmationAction) {
                    Button("Done") { dismiss() }
                }
            }
        }
        .tint(.velvetAccent)
        .preferredColorScheme(.dark)
    }

    private static var version: String {
        Bundle.main.object(forInfoDictionaryKey: "CFBundleShortVersionString") as? String ?? ""
    }
}

private struct Step: View {
    let number: Int
    let text: String

    init(_ number: Int, _ text: String) {
        self.number = number
        self.text = text
    }

    var body: some View {
        HStack(alignment: .firstTextBaseline, spacing: 12) {
            Text("\(number)")
                .font(.footnote.bold())
                .frame(width: 24, height: 24)
                .background(Color.velvetAccent, in: Circle())
                .foregroundStyle(Color.velvet)
            Text(text)
        }
        .accessibilityElement(children: .combine)
    }
}

private struct Fix: View {
    let problem: String
    let solution: String

    init(_ problem: String, _ solution: String) {
        self.problem = problem
        self.solution = solution
    }

    var body: some View {
        VStack(alignment: .leading, spacing: 4) {
            Text(problem).font(.subheadline.bold())
            Text(solution).font(.subheadline).foregroundStyle(.secondary)
        }
        .accessibilityElement(children: .combine)
    }
}
