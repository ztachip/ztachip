# SPDX-License-Identifier: Apache-2.0
# MobileNetV3-Small camera demo. Press the board button or F1 in PC Sim to exit.
import zta

try:
    camera = zta.TensorCamera()
    screen = zta.TensorDisplay()
    square = zta.Tensor()
    image = zta.Tensor()

    # Load once and get the model resolution before building the graph.
    classifier = zta.GraphNodeImageClassifier(image, "MOBILENETV3")
    side = classifier.GetInputSize()

    # Match the C++ demo. The middle 420 x 420 pixels of a 640 x 480
    # frame keep their aspect ratio when resized to the square input.
    crop = zta.GraphNodeCopyAndTransform(
        camera, square, zta.COLOR, zta.PLANAR, zta.UINT8,
        110, 30, 420, 420, 0, 0, 420, 420)
    resize = zta.GraphNodeResize(square, image, side, side)
    preview = zta.GraphNodeCopyAndTransform(
        camera, screen, zta.COLOR, zta.INTERLEAVED, zta.UINT8)
    graph = zta.Graph(crop, resize, classifier, preview)

    while zta.ButtonState() == 0:
        if not zta.CameraCapture():
            continue
        _ = zta.GetElapsedTimeMsec()
        graph.Run()
        elapsed = zta.GetElapsedTimeMsec()
        zta.CanvasDrawText('MobileNetV3 {} ms'.format(elapsed), 0, 0)
        row = 16
        for score, label in classifier.GetTop5():
            # The classifier returns an unsigned byte for probability * 256.
            percent = (score * 100 + 128) >> 8
            zta.CanvasDrawText('{}% {}'.format(percent, label), row, 0)
            row += 16
        zta.DisplayFlushCanvas()
finally:
    zta.DeleteAll()
