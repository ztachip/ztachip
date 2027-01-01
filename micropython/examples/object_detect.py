# YOLOv10n camera demo. Prepare YOLOV10.ZUF before running on the FPGA.
# The camera keeps refreshing while YOLO works on a private copy of a frame.
import zta

inference = None
try:
    camera = zta.TensorCamera()
    screen = zta.TensorDisplay()
    planar = zta.Tensor()
    modelInput = zta.Tensor()

    # Only the fast camera copy writes the display. Keep it out of the YOLO graph.
    preview = zta.GraphNodeCopyAndTransform(camera, screen, zta.COLOR, zta.INTERLEAVED, zta.UINT8)
    display = zta.Graph(preview)

    # Read the model size once. The resize must precede detection in graph order.
    detector = zta.GraphNodeObjectDetection(modelInput, "YOLOV10")
    side = detector.GetInputSize()
    color = zta.GraphNodeCopyAndTransform(camera, planar, zta.COLOR, zta.PLANAR, zta.UINT8)
    resize = zta.GraphNodeResize(planar, modelInput, side, side)
    inference = zta.Graph(color, resize, detector)

    haveFrame = False
    objects = []
    title = 'YOLOv10n'
    while zta.ButtonState() == 0:
        if zta.CameraCapture():
            display.Run()
            haveFrame = True
            # Redraw the last complete result on every new camera buffer.
            zta.CanvasDrawText(title, 0, 0)
            for left, top, right, bottom, percent, label in objects:
                zta.CanvasDrawText(label, top, left)
                zta.CanvasDrawRectangle((top, left), (bottom, right))
            zta.DisplayFlushCanvas()

        # Continue between captures too. A short native slice keeps the
        # camera responsive without polling every accelerator job in Python.
        if haveFrame:
            if not inference.IsBusy():
                _ = zta.GetElapsedTimeMsec()  # Start timing this detection.
            inference.RunWithTimeout(1)
            if not inference.IsBusy():
                elapsed = zta.GetElapsedTimeMsec()
                objects = detector.GetObjects()
                title = 'YOLOv10n {} ms'.format(elapsed)
finally:
    if inference is not None:
        inference.Abort()
    zta.DeleteAll()
