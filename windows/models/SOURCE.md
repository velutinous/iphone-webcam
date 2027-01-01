# The person finder's model

`person.onnx` finds the people in a webcam's picture. It is MediaPipe Selfie Segmentation by Google (landscape
version, 256x144), converted to ONNX by onnx-community. Licence: Apache 2.0, the same text as
[LICENSE](../../LICENSE).

- From: https://huggingface.co/onnx-community/mediapipe_selfie_segmentation_landscape (`onnx/model.onnx`,
  revision `2497d5bec26c626c7b3c4edc6e1fefc21b64f6c3`)
- SHA-256: `7a0adcfdb1715d3b0ff0f61486d8a181c33f4a208343a5abfccbc6540e872d24`

It runs with ONNX Runtime (MIT, by Microsoft), which `scripts/get-onnxruntime.ps1` downloads for the build.
`onnxruntime.dll` needs these files of the Visual C++ runtime beside it, because not every PC has them:
`msvcp140.dll`, `msvcp140_1.dll`, `vcruntime140.dll`, and on x64 also `vcruntime140_1.dll`.
