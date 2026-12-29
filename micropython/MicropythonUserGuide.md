[&#8592; Home](../Documentation/index.md)

# ztachip MicroPython User Guide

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
    - [1.2.6 GraphNodeResize](#126-graphnoderesizewidthheight)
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
  - [3.3 zta.CanvasDrawRectangle](#33-ztacanvasdrawrectangletop_left_rowtop_lef_colbot_right_rowbot_right_col)
  - [3.4 zta.DisplayFlushCanvas](#34-ztadisplayflushcanvas)
- [4. Camera function](#4-camera-function)
  - [4.1 CameraCapture](#41-cameracapture)
- [5. Miscellaneous functions](#5-miscellaneous-functions)
  - [5.1 SetLed](#51-setledledval)
  - [5.2 ButtonState](#52-buttonstate)
  - [5.3 GetElapsesTimeMsec](#53-getelapsestimemsec)
  - [5.4 DeleteAll](#54-deleteall)

</details>

## 1. Introduction

ztachip provides a Python interface to construct a graph of execution and then to schedule for the execution of the Graph.

Graph performs many vision and AI tasks. The execution of the Graph is running with full ztachip acceleration mode so there is not much loss of performance when applications are running as python programs.

A Graph object is composed of GraphNode objects and Tensor objects:

- Tensors are data objects used to pass data between GraphNodes

- GraphNode is the processing node of a Graph. It performs on the input Tensors and produces output on the output Tensors.

ztachip python programming begins with the import of module zta

```python
import zta
```

Many examples on how to use the Python API are provided [here](examples)

### 1.1 Tensor objects

There are 3 types of tensors to be created by the functions below

- TensorCamera(): Tensor that is mapped to image capture from Camera

- TensorDisplay(): Tensor that is mapped to the display canvas. Display canvas are working copy for the next display output.

- Tensor(): temporary tensor used to carry intermediate results between GraphNodes.

### 1.2 GraphNode objects

<a id="121-graphnodecopyandtransforminputoutputcolorformatrowcol"></a>

#### 1.2.1 GraphNodeCopyAndTransform

`zta.GraphNodeCopyAndTransform(input, output, color, format, dtype)` copies and converts a tensor. Append either `row, col` for display placement or eight region arguments as in the [vision encoder example](#1210-graphnodevisionencoder).

Parameters:

| Name | Description |
| --- | --- |
| input | input tensor to this GraphNode |
| output | output tensor from this GraphNode |
| color | color of the resulted output tensor<br>zta.MONO1: Single channel monochrome<br>zta.MONO3: 3-channel monochrome where R,G,B channels have same value.<br>zta.COLOR: 3-channel RGB color. |
| format | Format of the resulted output tensor<br>zta.PLANAR: channels are separated as RRR....GGG....BBB....<br>zta.INTERLEAVED: channels are separated as RGBRGBRGB.... |
| dtype | Output element type, for example `zta.UINT8` or `zta.INT8`. |
| row, col | Display position, defaulting to (0, 0). |
| clip_x, clip_y, clip_w, clip_h | Source rectangle in pixels. |
| dst_x, dst_y, dst_w, dst_h | Destination origin and output dimensions in pixels. |

#### 1.2.2 GraphNodeCanny(input,output)

This graphNode performs Canny edge detection algorithm.

Edge detection threshold is set by GraphNodeCanny.SetThreshold(loThreshold,hiThreshold)

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to be color=zta.MONO1 and format=zta.PLANAR. |
| output | Output tensor. It has color=zta.MONO1 and format=zta.PLANAR |

#### 1.2.3 GraphNodeGaussian(input,output)

This graphNode performs Gaussian blurring algorithm.

Gaussian sigma is set by GraphNodeGaussian.SetSigma(sigma)

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to be color=zta.COLOR and format=zta.PLANAR. |
| output | Output tensor. Output has color=zta.COLOR and format=zta.PLANAR |

#### 1.2.4 GraphNodeHarris(input)

This graphNode performs Harris-Corner point-of-interest detection algo.

The resulted point-of-interests are then retrieved by calling GetPOI() which returns a list of POI coordinates [col,row]....

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to be color=zta.MONO1 and format=zta.PLANAR. |

#### 1.2.5 GraphNodeOpticalFlow(input,output)

This GraphNode performs motion detection using OpticalFlow algo.

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to have color=zta.COLOR and format=zta.PLANAR |
| output | Motion is produced as color-coded pixel. Output has color=zta.COLOR and format=zta.PLANAR |

#### 1.2.6 GraphNodeResize(width,height)

This GraphNode performs image resize. Currently only image reduction is supported.

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to have color=zta.COLOR and format=zta.PLANAR |
| output | Output tensor has color=zta.COLOR and format=zta.PLANAR |

#### 1.2.7 GraphNodeImageClassifier(input)

This GraphNode performs Mobinet image classification from TensorFlowLite.

Top 5 classification results are returned by calling GraphNodeImageClassifier.GetTop5 which returns a list of 5 tuples [probability,name]...

Parameters:

| Name | Description |
| --- | --- |
| input | Input tensor. This node expects input to have color=zta.COLOR and format=zta.PLANAR and image size=224x224 |

#### 1.2.8 GraphNodeObjectDetection(input)

Use `zta.GraphNodeObjectDetection(input)` for YOLOv10n. The MicroPython firmware includes the 320 × 320 detector. See the Vision-AI guide to [build a different resolution](../Documentation/visionai_programmer_guide.md#42-create-a-yolov10n-model) and [install the model](../Documentation/visionai_programmer_guide.md#45-install-and-verify-models).

```python
import zta

camera = zta.TensorCamera()
rgb = zta.Tensor()
image = zta.Tensor()
copy = zta.GraphNodeCopyAndTransform(camera, rgb, zta.COLOR, zta.PLANAR, zta.UINT8)
detector = zta.GraphNodeObjectDetection(image)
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

`GetInputSize()` reads the square side from the loaded model. Use it in place of a hard-coded resize. `GetObjects()` returns a list of up to four tuples after the graph finishes. The coordinates use full-display pixels and the confidence is an integer percentage. Drawing functions accept row first, so pass `(top, left)` and `(bottom, right)`. For a half-size tile divide both coordinates by two. A missing or mismatched model raises `ValueError`. See [object_detect.py](examples/object_detect.py) and the [four-panel example](examples/advanced_example.py).

#### 1.2.9 GraphNodeLLM

Follow the [SmolVLM2 conversion instructions](../Documentation/visionai_programmer_guide.md#43-create-smolvlm2-models) and the [installation table](../Documentation/visionai_programmer_guide.md#41-choose-the-model-files). For the shared prompt and memory rules see [GraphNodeLLM](../Documentation/visionai_programmer_guide.md#38-graphnodellm).

`zta.GraphNodeLLM(modelFile, systemPrompt, temperature, top_p, min_p, top_k, maxTokenResponse)` loads the text model and queues the system prompt. Pass all seven arguments in order. A temperature of zero selects greedy decoding and ignores the three sampling filters. This example limits each reply to 40 tokens.

```python
import zta

system = "You are a helpful assistant"
llm = zta.GraphNodeLLM("TEXT_ZTA.ZUF", system, 0.0, 0.0, 0.0, 0, 40)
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

Use `zta.GraphNodeVisionEncoder(modelFile, image, tokens)` with the [vision component and input format](../Documentation/visionai_programmer_guide.md#37-graphnodevisionencoder). The example below uses the `llm`, `system` and `ask` objects from the preceding section.

```python
camera = zta.TensorCamera()
image = zta.Tensor()
tokens = zta.Tensor()
copy = zta.GraphNodeCopyAndTransform(camera, image, zta.COLOR, zta.PLANAR,
                                     zta.INT8, 64, -16, 512, 512, 0, 0, 512, 512)
encoder = zta.GraphNodeVisionEncoder("VISION_ZTA_Z.ZUF", image, tokens)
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

Start or resume the graph for one time slice. The timeout is a cooperative budget in milliseconds. A running operation may take longer.

### 2.3 Graph.IsBusy()

Return `True` while execution is incomplete. Call `RunWithTimeout()` again to continue, as in [ask()](#129-graphnodellm).

### 2.4 Graph.Abort()

`graph.Abort()` calls `Graph::Abort()`. It waits for hardware requests already submitted, skips the remaining steps and returns the graph to idle. The next run starts at the first node. Nodes retain their own state and memory.

- To cancel a reply, call `chat.Abort()` followed by `llm.Clear()`. Resubmit any system or image prompt interrupted before its tokens were cached.
- To cancel image encoding, call `vision.Abort()` followed by `encoder.Reset()`. Discard the unfinished output. If the decoder was reset, call `llm.SystemPrompt(system)` before resuming text chat.

## 3. Drawing functions

Drawing is done on a canvas work area defined by TensorDisplay and not directly to the display.

### 3.1 zta.CanvasDrawText(text,row,col)

Draw a string at location [row,col].

Parameters:

| Name | Description |
| --- | --- |
| text | String to be displayed. |
| row | Row where the string is displayed. |
| col | Column where the string is displayed. |

### 3.2 zta.CanvasDrawPoint(r,c)

Draw a point at location [row,col].

Parameters:

| Name | Description |
| --- | --- |
| r | Row where the point is drawn. |
| c | Column where the point is drawn. |

### 3.3 zta.CanvasDrawRectangle([top_left_row,top_lef_col],[bot_right_row,bot_right_col])

Draw a rectangle by specifying the topleft and botright corners.

Parameters:

| Name | Description |
| --- | --- |
| top_left_row | Row of the top-left corner of the rectangle. |
| top_lef_col | Column of the top-left corner of the rectangle. |
| bot_right_row | Row of the bottom-right corner of the rectangle. |
| bot_right_col | Column of the bottom-right corner of the rectangle. |

### 3.4 zta.DisplayFlushCanvas()

Flush the canvas to the display screen.

## 4. Camera function

### 4.1 CameraCapture()

Return True is a new camera capture becomes available, False otherwise.

## 5. Miscellaneous functions

### 5.1 SetLed(ledVal)

Set LED.

Parameters:

| Name | Description |
| --- | --- |
| ledVal | Bit mask selecting which LEDs are on. Bit 0 is the first LED, bit 1 the second, and so on. |

### 5.2 ButtonState()

Return button state (True is pressed, False otherwise).

### 5.3 GetElapsesTimeMsec()

Return time in msec from previous call to this function.

### 5.4 DeleteAll()

To release all previously allocated Graph, GraphNode and Tensor objects. Call before exiting Python program.
