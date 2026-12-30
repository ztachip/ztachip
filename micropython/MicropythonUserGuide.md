[&#8592; Home](../Documentation/index.md)

# ZTACHIP MicroPython User Guide

<details>
<summary><b>Contents</b></summary>

- [1. Introduction](#1-introduction)
  - [1.1 Tensor objects](#11-tensor-objects)
  - [1.2 GraphNode objects](#12-graphnode-objects)
    - [1.2.1 GraphNodeCopyAndTransform](#121-graphnodecopyandtransform)
    - [1.2.2 GraphNodeCanny](#122-graphnodecannyinputoutput)
    - [1.2.3 GraphNodeGaussian](#123-graphnodegaussianinputoutput)
    - [1.2.4 GraphNodeHarris](#124-graphnodeharrisinput)
    - [1.2.5 GraphNodeOpticalFlow](#125-graphnodeopticalflowinputoutput)
    - [1.2.6 GraphNodeResize](#126-graphnoderesizeinput-output-width-height)
    - [1.2.7 GraphNodeImageClassifier](#127-graphnodeimageclassifierinput)
    - [1.2.8 GraphNodeObjectDetection](#128-graphnodeobjectdetectioninput)
    - [1.2.9 GraphNodeLLM](#129-graphnodellm)
    - [1.2.10 GraphNodeVisionEncoder](#1210-graphnodevisionencoder)
- [2. Graph object](#2-graph-object)
  - [2.1 Graph.Run](#21-graphrun)
  - [2.2 Graph.RunWithTimeout](#22-graphrunwithtimeouttimeout_in_ms)
  - [2.3 Graph.IsBusy](#23-graphisbusy)
  - [2.4 Graph.Abort](#24-graphabort)
- [3. Drawing functions](#3-drawing-functions)
  - [3.1 zta.CanvasDrawText](#31-ztacanvasdrawtexttextrowcol)
  - [3.2 zta.CanvasDrawPoint](#32-ztacanvasdrawpointrc)
  - [3.3 zta.CanvasDrawRectangle](#33-ztacanvasdrawrectangletop_left-bottom_right)
  - [3.4 zta.DisplayFlushCanvas](#34-ztadisplayflushcanvas)
- [4. Camera function](#4-camera-function)
  - [4.1 CameraCapture](#41-cameracapture)
- [5. Miscellaneous functions](#5-miscellaneous-functions)
  - [5.1 SetLed](#51-setledledval)
  - [5.2 ButtonState](#52-buttonstate)
  - [5.3 GetElapsedTimeMsec](#53-getelapsedtimemsec)
  - [5.4 DeleteAll](#54-deleteall)

</details>

## 1. Introduction

Import `zta`, connect processing nodes with tensors and pass the nodes to `zta.Graph` in execution order. The board runs the accelerated kernels. PC Sim runs the same graph with reference kernels.

```python
import zta
```

For a working example, try [object detection](examples/object_detect.py), [Multitask](examples/advanced_example.py) or the [visual chatbot](examples/chatbot.py). Follow the [VisionAI model instructions](../Documentation/visionai_programmer_guide.md#41-choose-the-model-files) before running them. Missing or incompatible models raise `ValueError` and show recovery steps on the console and display.

### 1.1 Tensor objects

| Constructor | Use |
| --- | --- |
| `zta.TensorCamera()` | Read the latest captured frame. |
| `zta.TensorDisplay()` | Write to the display canvas. |
| `zta.Tensor()` | Pass a result from one node to the next. |

### 1.2 GraphNode objects

<a id="121-graphnodecopyandtransforminputoutputcolorformatrowcol"></a>

#### 1.2.1 GraphNodeCopyAndTransform

`zta.GraphNodeCopyAndTransform(input, output, color, format, dtype)` copies and converts a tensor. Append either `row, col` for display placement or eight region arguments as in the [vision encoder example](#1210-graphnodevisionencoder).

| Argument | Meaning |
| --- | --- |
| `input`, `output` | Source and destination tensors. |
| `color` | `zta.MONO1` for one grayscale channel, `zta.MONO3` for three identical channels or `zta.COLOR` for RGB. |
| `format` | `zta.PLANAR` groups pixels by channel. `zta.INTERLEAVED` groups channels by pixel. |
| `dtype` | Output type, such as `zta.UINT8` or `zta.INT8`. |
| `row, col` | Display origin. Defaults to `(0, 0)`. |
| `clip_x, clip_y, clip_w, clip_h` | Source rectangle in pixels. |
| `dst_x, dst_y, dst_w, dst_h` | Destination origin and canvas size. |

#### 1.2.2 GraphNodeCanny(input,output)

[Detect edges](examples/edge_detection.py) in a planar grayscale image. The output is also planar grayscale. Call `node.SetThreshold(low, high)` to adjust sensitivity.

#### 1.2.3 GraphNodeGaussian(input,output)

[Blur an image](examples/blurring.py) with a Gaussian filter. Use planar input and output. Call `node.SetSigma(sigma)` to adjust the blur.

#### 1.2.4 GraphNodeHarris(input)

[Find corners](examples/point_of_interest.py) in a planar grayscale image. After the graph finishes, `node.GetPOI()` returns up to 32 `(column, row)` pairs. Draw each point with `zta.CanvasDrawPoint(row, column)`.

#### 1.2.5 GraphNodeOpticalFlow(input,output)

[Estimate motion](examples/motion_detect.py) between consecutive planar grayscale frames. The output is a planar RGB image showing motion in color.

<a id="126-graphnoderesizewidthheight"></a>

#### 1.2.6 GraphNodeResize(input, output, width, height)

Resize a planar `zta.UINT8` image. Pass the destination width and height in pixels. For YOLOv10n, use `detector.GetInputSize()` for both.

#### 1.2.7 GraphNodeImageClassifier(input)

[Classify a 224 × 224 planar RGB image](examples/image_classification.py) with MobileNetV2. After the graph finishes, `node.GetTop5()` returns five `(score, label)` pairs.

#### 1.2.8 GraphNodeObjectDetection(input)

[YOLOv10n](../Documentation/visionai_programmer_guide.md#311-graphnodeyolo) accepts planar RGB input. The optional second argument defaults to `"YOLOV10"`. Read the model size before creating the resize node.

```python
import zta

camera = zta.TensorCamera()
rgb = zta.Tensor()
image = zta.Tensor()
copy = zta.GraphNodeCopyAndTransform(camera, rgb, zta.COLOR, zta.PLANAR, zta.UINT8)
detector = zta.GraphNodeObjectDetection(image, "YOLOV10")
side = detector.GetInputSize()
resize = zta.GraphNodeResize(rgb, image, side, side)
graph = zta.Graph(copy, resize, detector)
while not zta.CameraCapture():
    pass
graph.Run()
for left, top, right, bottom, percent, label in detector.GetObjects():
    print(label, percent, left, top, right, bottom)
zta.DeleteAll()
```

`GetObjects()` returns up to four detections. The coordinates use full-display pixels. Confidence is an integer percentage. To draw a box, call `zta.CanvasDrawRectangle((top, left), (bottom, right))`. Halve both coordinates for a half-size tile.

For live video, run a separate display graph while inference works on the previous frame. [object_detect.py](examples/object_detect.py) uses `RunWithTimeout(1)` between captures. [Multitask](examples/advanced_example.py) gives inference 15 ms at a time.

#### 1.2.9 GraphNodeLLM

Pass `"SMOLVLM2"` to both the language and vision nodes. They share the same model file. See [GraphNodeLLM](../Documentation/visionai_programmer_guide.md#38-graphnodellm) for prompt and memory management.

`zta.GraphNodeLLM(modelId, systemPrompt, temperature, top_p, min_p, top_k, maxTokenResponse)` loads the text model and queues the system prompt. Pass all seven arguments in order. A temperature of zero selects greedy decoding and ignores the three sampling filters. This example limits each reply to 40 tokens.

```python
import zta

system = "You are a helpful assistant"
llm = zta.GraphNodeLLM("SMOLVLM2", system, 0.0, 0.0, 0.0, 0, 40)
chat = zta.Graph(llm)

def ask(question):
    llm.UserPrompt(question)
    while True:
        chat.RunWithTimeout(40)
        print(llm.Response(), end="")
        if not chat.IsBusy():
            break
    print()
    llm.Clear()
```

Call `ask("What is a neural network?")` for text chat. Prompts run in submission order when the graph executes. Only a user prompt requests an answer.

`Response()` returns and removes the generated text. Read it after each slice. Use `Clear()` between questions about the same image and `Reset()` before processing a new image.

#### 1.2.10 GraphNodeVisionEncoder

Use `zta.GraphNodeVisionEncoder(modelId, image, tokens)` with the [vision component and input format](../Documentation/visionai_programmer_guide.md#37-graphnodevisionencoder). The example below uses the `llm`, `system` and `ask` objects from the preceding section.

```python
camera = zta.TensorCamera()
image = zta.Tensor()
tokens = zta.Tensor()
copy = zta.GraphNodeCopyAndTransform(camera, image, zta.COLOR, zta.PLANAR,
                                     zta.INT8, 64, -16, 512, 512, 0, 0, 512, 512)
encoder = zta.GraphNodeVisionEncoder("SMOLVLM2", image, tokens)
vision = zta.Graph(copy, encoder)

# Run once per new image, using llm and ask() from the previous section.
llm.Reset()
while not zta.CameraCapture():
    pass
vision.Run()
encoder.Reset()
llm.SystemPrompt(system)
llm.VisionPrompt(tokens)
ask("What do you see?")
ask("What colors do you see?")
```

The two graphs take turns using working memory. `encoder.Reset()` releases the encoder workspace and keeps its weights and output tensor. The first question processes the image tokens. Later calls to `ask()` reuse their cached state. See [chatbot.py](examples/chatbot.py) for camera capture with interruptible execution.

## 2. Graph object

Pass nodes to `zta.Graph(...)` in execution order.

### 2.1 Graph.Run()

Run the graph to completion before returning.

### 2.2 Graph.RunWithTimeout(timeout_in_ms)

Start or resume the graph. A positive timeout lets multiple steps share one budget in milliseconds, including waits for accelerator jobs. Execution stops when the graph completes or the budget expires between steps. One step may overrun. Use `0` to attempt just one step. A negative timeout raises `ValueError`. Check `IsBusy()` before reading the results.

### 2.3 Graph.IsBusy()

Return `True` while execution is incomplete. Call `RunWithTimeout()` again to continue, as in [ask()](#129-graphnodellm).

### 2.4 Graph.Abort()

`graph.Abort()` calls `Graph::Abort()`. It waits for hardware requests already submitted, skips the remaining steps and returns the graph to idle. The next run starts at the first node. Nodes retain their own state and memory.

- To cancel a reply, call `chat.Abort()` followed by `llm.Clear()`. Resubmit any system or image prompt interrupted before its tokens were cached.
- To cancel image encoding, call `vision.Abort()` followed by `encoder.Reset()`. Discard the unfinished output. If the decoder was reset, call `llm.SystemPrompt(system)` before resuming text chat.

## 3. Drawing functions

Draw on the `TensorDisplay` canvas, then call `zta.DisplayFlushCanvas()` once per frame. Drawing coordinates take the row first.

### 3.1 zta.CanvasDrawText(text,row,col)

Draw `text` starting at `(row, col)`.

### 3.2 zta.CanvasDrawPoint(r,c)

Mark a point at row `r` and column `c`.

<a id="33-ztacanvasdrawrectangletop_left_rowtop_lef_colbot_right_rowbot_right_col"></a>

### 3.3 zta.CanvasDrawRectangle(top_left, bottom_right)

Pass two tuples, `(top, left)` and `(bottom, right)`, in pixels.

### 3.4 zta.DisplayFlushCanvas()

Show the completed canvas on the display.

## 4. Camera function

### 4.1 CameraCapture()

`zta.CameraCapture()` returns `True` when a new frame is available and `False` otherwise.

## 5. Miscellaneous functions

### 5.1 SetLed(ledVal)

`zta.SetLed(ledVal)` accepts a bit mask. Bit 0 controls the first LED, bit 1 the second and so on.

### 5.2 ButtonState()

`zta.ButtonState()` returns zero when no button is pressed. In PC Sim, press `F1` to simulate a button press.

<a id="53-getelapsestimemsec"></a>

### 5.3 GetElapsedTimeMsec()

Call `zta.GetElapsedTimeMsec()` once before the operation and again after it. The second call returns the elapsed milliseconds.

### 5.4 DeleteAll()

Call `zta.DeleteAll()` when the script finishes to release its graphs, nodes and tensors.
