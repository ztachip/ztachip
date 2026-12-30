# Multitask shows YOLOv10n, edges, Harris corners and optical flow in
# four tiles. The display graph runs once per camera frame. YOLO gets
# a 15 ms window between camera polls, as in the bare-metal demo.
import zta

camera = zta.TensorCamera()
screen = zta.TensorDisplay()
planar = zta.Tensor()
tile = zta.Tensor()
gray = zta.Tensor()
edges = zta.Tensor()
flow = zta.Tensor()
modelInput = zta.Tensor()

# One conversion and one downscale feed all four 320 x 240 tiles.
color = zta.GraphNodeCopyAndTransform(camera, planar, zta.COLOR, zta.PLANAR, zta.UINT8)
scale = zta.GraphNodeResize(planar, tile, 320, 240)
mono = zta.GraphNodeCopyAndTransform(tile, gray, zta.MONO1, zta.PLANAR, zta.UINT8)
canny = zta.GraphNodeCanny(gray, edges)
harris = zta.GraphNodeHarris(gray)
motion = zta.GraphNodeOpticalFlow(gray, flow)

# Canvas positions are (row, column). Draw boxes and corners after display.Run().
topLeft = zta.GraphNodeCopyAndTransform(tile, screen, zta.COLOR, zta.INTERLEAVED, zta.UINT8, 0, 0)
topRight = zta.GraphNodeCopyAndTransform(edges, screen, zta.MONO3, zta.INTERLEAVED, zta.UINT8, 0, 320)
bottomLeft = zta.GraphNodeCopyAndTransform(tile, screen, zta.COLOR, zta.INTERLEAVED, zta.UINT8, 240, 0)
bottomRight = zta.GraphNodeCopyAndTransform(flow, screen, zta.COLOR, zta.INTERLEAVED, zta.UINT8, 240, 320)
display = zta.Graph(color, scale, topLeft, mono, canny, topRight,
                    harris, bottomLeft, motion, bottomRight)

# Reuse the full-resolution planar RGB image. A private resized copy lets
# the display graph refresh the camera input during the rest of inference.
detector = zta.GraphNodeObjectDetection(modelInput, "YOLOV10")
side = detector.GetInputSize()
resize = zta.GraphNodeResize(planar, modelInput, side, side)
inference = zta.Graph(resize, detector)

haveFrame = False
objects = []
try:
    while zta.ButtonState() == 0:
        if zta.CameraCapture():
            display.Run()
            haveFrame = True
            zta.CanvasDrawText('Multitask', 0, 0)
            for point in harris.GetPOI():
                zta.CanvasDrawPoint(point[1] + 240, point[0])
            # GetObjects uses full camera coordinates. The tile is half size.
            for left, top, right, bottom, percent, label in objects:
                zta.CanvasDrawText(label, top >> 1, left >> 1)
                zta.CanvasDrawRectangle((top >> 1, left >> 1), (bottom >> 1, right >> 1))
            zta.DisplayFlushCanvas()

        # Wait for the first planar frame, then resume even if the camera
        # has no new frame. Keep drawing the previous boxes until completion.
        if haveFrame:
            inference.RunWithTimeout(15)
            if not inference.IsBusy():
                objects = detector.GetObjects()
finally:
    inference.Abort()
    zta.DeleteAll()
