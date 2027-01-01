# SPDX-License-Identifier: Apache-2.0
# Paste into the PC Sim MicroPython REPL with the default 224 and 320 models.
# Set ZTA_CAMERA to the absolute path of SW/sim_pc/camera.bmp before launch.
# Both graphs use the same captured frame and stay live across all runs.
import zta

try:
    camera = zta.TensorCamera()
    square = zta.Tensor()
    small = zta.Tensor()
    rgb = zta.Tensor()
    large = zta.Tensor()
    classifier = zta.GraphNodeImageClassifier(small)
    detector = zta.GraphNodeObjectDetection(large)
    c = classifier.GetInputSize()
    d = detector.GetInputSize()
    assert (c, d) == (224, 320)
    assert classifier.GetTop5() == [] and detector.GetObjects() == []

    crop = zta.GraphNodeCopyAndTransform(
        camera, square, zta.COLOR, zta.PLANAR, zta.UINT8,
        110, 30, 420, 420, 0, 0, 420, 420)
    classify = zta.Graph(crop, zta.GraphNodeResize(square, small, c, c), classifier)
    copy = zta.GraphNodeCopyAndTransform(camera, rgb, zta.COLOR, zta.PLANAR, zta.UINT8)
    detect = zta.Graph(copy, zta.GraphNodeResize(rgb, large, d, d), detector)

    while not zta.CameraCapture():
        pass
    classify.Run()
    detect.Run()
    # Check rank, score units and full-display box scaling against the
    # bundled image. The next two runs exercise the opposite graph order.
    predictions = classifier.GetTop5()
    boxes = detector.GetObjects()
    assert predictions == [(146, "tiger cat"), (60, "tabby"), (39, "Egyptian cat"),
                           (6, "conch"), (0, "Irish terrier")]
    assert boxes == [(340, 24, 638, 374, 50, "cat")]
    for graph in (detect, classify):
        graph.RunWithTimeout(0)
        assert graph.IsBusy()
        while graph.IsBusy():
            graph.RunWithTimeout(1)
    assert classifier.GetTop5() == predictions
    assert detector.GetObjects() == boxes
finally:
    zta.DeleteAll()

# Labels returned to Python are still readable after the models are released.
assert predictions[0][1] == "tiger cat" and boxes[0][5] == "cat"
print("CNN PASS")
