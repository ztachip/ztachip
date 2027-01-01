[&#8592; Home](index.md)

# ZTACHIP VisionAI Programmer’s Guide

<details>
<summary><b>Contents</b></summary>

- [1. Introduction](#1-introduction)
- [2. Graph framework](#2-graph-framework)
  - [2.1 Graph structure](#21-graph-structure)
  - [2.2 TENSOR](#22-tensor)
    - [2.2.1 Class Interface](#221-class-interface)
    - [2.2.2 Data Types](#222-data-types)
  - [2.3 Connecting nodes](#23-connecting-nodes)
  - [2.4 Graph](#24-graph)
    - [2.4.1 Class Interface](#241-class-interface)
    - [2.4.2 Example running a single graph](#242-example-running-a-single-graph)
    - [2.4.3 Example running multiple graphs](#243-example-running-multiple-graphs)
    - [2.4.4 Cancelling a running graph](#244-cancelling-a-running-graph)
- [3. Graph nodes](#3-graph-nodes)
  - [3.1 GraphNodeCanny](#31-graphnodecanny)
  - [3.2 GraphNodeColorAndReshape](#32-graphnodecolorandreshape)
  - [3.3 GraphNodeGaussian](#33-graphnodegaussian)
  - [3.4 GraphNodeHarris](#34-graphnodeharris)
  - [3.5 GraphNodeOpticalFlow](#35-graphnodeopticalflow)
  - [3.6 GraphNodeResize](#36-graphnoderesize)
  - [3.7 GraphNodeVisionEncoder](#37-graphnodevisionencoder)
  - [3.8 GraphNodeLLM](#38-graphnodellm)
  - [3.9 GraphNodeEqualize](#39-graphnodeequalize)
  - [3.10 Image classification](#310-image-classification)
    - [3.10.1 GraphNodeClassification](#3101-graphnodeclassification)
    - [3.10.2 Build the camera graph](#3102-build-the-camera-graph)
  - [3.11 Object detection](#311-object-detection)
    - [3.11.1 GraphNodeYolo](#3111-graphnodeyolo)
    - [3.11.2 Run the detector](#3112-run-the-detector)

</details>

## 1. Introduction

A graph connects camera input, image processing and inference. PC Sim runs the reference kernels on the host. The board runs the accelerated kernels. Both use the same graph and model IDs.

Choose a node according to the result you need from each frame.

| Task | C++ class | Model | Result |
| --- | --- | --- | --- |
| [Image classification](#310-image-classification) | `GraphNodeClassification` | MobileNetV3-Small | Five likely ImageNet labels for one crop |
| [Object detection](#311-object-detection) | `GraphNodeYolo` | YOLOv10n | Up to four objects with COCO labels and bounding boxes |
| [Visual chat](#384-asking-about-a-frame) | `GraphNodeVisionEncoder` and `GraphNodeLLM` | SmolVLM2 | A reply to a question about the image |

For Python scripts, see the [MicroPython guide](../micropython/MicropythonUserGuide.md).

## 2. Graph framework

| Class | Role |
| --- | --- |
| [TENSOR](#22-tensor) | Holds an input, an intermediate result or an output. |
| [GraphNodeResize](#36-graphnoderesize) | Scales an image to the dimensions required by the next node. |
| [Graph](#24-graph) | Runs the nodes in the order you add them. |

### 2.1 Graph structure

The object detection graph below converts a camera frame into three color planes, resizes them and detects objects. Each pair of consecutive nodes shares a tensor. The application reads the boxes from the detector after the graph finishes.

![Object detection graph with the frame, RGB planes, model input and detected objects](assets/visionai-graph-objects.svg)

### 2.2 TENSOR

A tensor describes the shape, data type, layout and storage of a value.

Data exchange between graph nodes are TENSOR objects.

#### 2.2.1 Class Interface

##### 2.2.1.1 TENSOR()

Default constructor without initialization.

##### 2.2.1.2 TENSOR( TensorDataType _dataType, TensorFormat _fmt, TensorObjType objType, std::vector<int> &dim, void *shm)

Constructor with initialization.

Input

| Name | Description |
| --- | --- |
| _dataType | Tensor element type. See TensorDataType in section 2.2.2.1. |
| _fmt | Tensor layout. See TensorFormat in section 2.2.2.2. |
| objType | Tensor object type. See TensorObjType in section 2.2.2.3. |
| dim | Dimension size of this tensor. |
| shm | Pass zero to let the tensor allocate and free its own buffer. Otherwise the caller owns the supplied memory block. |

##### 2.2.1.3 ZtaStatus Create( TensorDataType _dataType, TensorFormat _fmt, TensorObjType _objType, std::vector<int> &dim, ZTA_SHARED_MEM _shm=0)

Call to initialize this object when default constructor was used.

Parameters are like 1.2.1.2

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.4 ZtaStatus Clone(TENSOR *other)

To initialize this object to have the same parameters as another tensor.

New memory block is also allocated and initialized to have the same contents as the other tensor.

Input

| Name | Description |
| --- | --- |
| other | Reinitialize this tensor with contents of 'other' tensor. |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.5 ZtaStatus Alias(TENSOR *other)

Initialize this object to be a reference to another TENSOR object.

Input

| Name | Description |
| --- | --- |
| other | The new tensor references the other tensor's data without taking ownership. |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.6 ZtaStatus Alias(void *_shm)

Data content for this tensor is a reference to a given allocated memory block.

This tensor does not own the memory block and will not free it upon completion.

Input

| Name | Description |
| --- | --- |
| _shm | This tensors data content is referencing '_shm' memory block. |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.7 ZtaStatus CreateWithBitmap( const char *bmpFile, TensorFormat fmt=TensorFormatSplit)

Initialize this tensor with the dimensions of a bitmap.

Load the bitmap content into this tensor.

Input

| Name | Description |
| --- | --- |
| bmpFile | Name of a 24-bit BMP file used to initialize the tensor. |
| Fmt | Tensor layout. See TensorFormat in section 2.2.2.2. |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.8 TensorDataType GetDataType()

Return data type of this tensor.

Reference 1.2.2.1 for TensorDataType definition.

##### 2.2.1.9 TensorFormat GetFormat()

Return data layout format of this tensor.

Reference 1.2.2.2 for TensorFormat definition.

##### 2.2.1.10 TensorObjType GetObjType()

Return object type of this tensor.

Reference 1.2.2.3 for TensorObjType definition.

##### 2.2.1.11 std::vector<int> *GetDimension()

Return dimension list of this tensor.

The list starts with size of outer-most dimension and ends with size inner-most dimension.

##### 2.2.1.12 int GetDimension(int _idx)

Return size of a dimension of this tensor.

Input

| Name | Description |
| --- | --- |
| _idx | Dimension index from 0 (outermost) to `num_dimension - 1` (innermost). |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.2.1.13 void *GetBuf()

Return data buffer address of this tensor.

##### 2.2.1.14 int GetBufLen()

Return total length of data buffer of this tensor.

##### 2.2.1.15 static size_t GetTensorSize(std::vector<int>& shape)

This is a utility function that returns the buffer size for a tensor with a particular dimension.

Size return is number of elements for the tensor.

#### 2.2.2 Data Types

##### 2.2.2.1 TensorDataType Enumeration

This class supports the following data types

| Name | Description |
| --- | --- |
| TensorDataTypeInt8 | Signed 8-bit integer. |
| TensorDataTypeUint8 | Unsigned 8-bit integer. |
| TensorDataTypeInt16 | Signed 16-bit integer. |
| TensorDataTypeUint16 | Unsigned 16-bit integer. |

##### 2.2.2.2 TensorFormat Enumeration

This enumeration supports for the following data layout format

| Name | Description |
| --- | --- |
| TensorFormatInterleaved | For a 3 × 2 tensor, memory order is `[0][0], [1][0], [2][0], [0][1], [1][1], [2][1]`. |
| TensorFormatSplit | For a 3 × 2 tensor, memory order is `[0][0], [0][1], [1][0], [1][1], [2][0], [2][1]`. |

##### 2.2.2.3 TensorObjType Enumeration

This enumeration supports the following tensor object types

| Name | Description |
| --- | --- |
| TensorObjTypeRGB | Object type is an image with pixel color in RGB order |
| TensorObjTypeBGR | Image with pixel color in BGR order |
| TensorObjTypeYUYV | Image in YUYV color space. |
| TensorObjTypeMonochrome | Monochrome image but in RGB format with R,G,B having same values |
| TensorObjTypeMonochromeSingleChannel | Monochrome image but only with 1 byte per pixel representing the intensity |
| TensorObjTypeUnknown | Unknown data object type |

### 2.3 Connecting nodes

Create the detector first so you can ask it for the required input size. Then connect the resize node to that input. The two nodes share `input`, so no application copy is necessary.

```cpp
// rgb is an existing planar RGB UINT8 tensor.
TENSOR input;
GraphNodeResize resize;
GraphNodeYolo detector;
Graph graph;

if (detector.Create(&input) != ZtaStatusOk) return ZtaStatusFail;
const int side = detector.Size();
if (resize.Create(&rgb, &input, side, side) != ZtaStatusOk) return ZtaStatusFail;
graph.Add(&resize);
graph.Add(&detector);
if (graph.Verify() != ZtaStatusOk) return ZtaStatusFail;
```

Creation order and execution order serve different purposes. `graph.Add` puts the resize before the detector so the image is ready when detection starts. The [complete camera example](#3112-run-the-detector) also converts the camera frame to planar RGB.

### 2.4 Graph

A [Graph](../SW/base/graph.h) schedules nodes in the order you add them. Keep the nodes and tensors alive while the graph uses them. Build and verify the graph once, then reuse it for successive frames.

#### 2.4.1 Class Interface

##### 2.4.1.1 Graph()

Default constructor of this class

##### 2.4.1.2 ZtaStatus Clear()

Reset the graph by clearing all the nodes.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.3 Add a node

Append a node with `graph.Add(&resize)`. The graph stores a pointer to the object.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.4 ZtaStatus Verify()

Check each node in execution order. This lets a producer allocate its output tensor before the consumer checks the dimensions and format.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.5 ZtaStatus Prepare()

Start scheduling from the first node of an idle graph. Each node retains its own state, including any cached prompts.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

<a id="2416-ztastatus-runsinglestep"></a>

##### 2.4.1.6 ZtaStatus Run(int timeout)

After `Prepare()`, pass a nonnegative timeout in milliseconds to run at most one node per call. The node controls when it yields. Call `Run(timeout)` again on `ZtaStatusPending`. `ZtaStatusOk` indicates completion.

##### 2.4.1.7 ZtaStatus RunUntilCompletion()

To execute the graph until completion.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.8 bool IsRunning()

Return true if graph is currently busy, false if graph is idle and ready to accept a new execution run.

##### 2.4.1.9 ZtaStatus Abort()

[Graph::Abort()](../SW/base/graph.cpp) stops scheduling nodes and waits for hardware jobs already submitted to this graph. It returns `ZtaStatusOk` with `IsRunning()` false. The node list, node state and allocated buffers remain intact.

Clear or reset the interrupted node before calling `Prepare()` again. See [cancelling a reply or image encoding](#244-cancelling-a-running-graph).

##### 2.4.1.10 ZtaStatus RunFor(int budgetMs)

After `Prepare()`, call `RunFor(15)` to advance as many steps as fit in a 15 ms window. The budget includes time spent waiting for queued jobs. Each step can finish past the deadline. A zero budget attempts one step. Resume on `ZtaStatusPending` and read results on `ZtaStatusOk`. The call stops at the end of the current graph even if time remains.

#### 2.4.2 Example running a single graph

Once the camera has supplied a new frame, prepare the verified graph and wait for its result. Keep the input pixels stable while the graph reads them.

```cpp
ZtaStatus runFrame(Graph &graph) {
    if (graph.Prepare() != ZtaStatusOk) return ZtaStatusFail;
    if (graph.RunUntilCompletion() != ZtaStatusOk) {
        graph.Abort();
        return ZtaStatusFail;
    }
    return ZtaStatusOk;
}
```

#### 2.4.3 Example running multiple graphs

A preview can refresh while detection is in progress. Use separate tensors for the preview and the detector’s saved frame. On each pass through the camera loop, run the preview if a new frame is ready and give the detector a short turn.

```cpp
// Call with a verified detection graph. Set newFrame only after copying
// a fresh input into a buffer that the idle detector can use.
ZtaStatus advanceDetection(Graph &detection, bool newFrame) {
    if (!detection.IsRunning()) {
        if (!newFrame) return ZtaStatusPending;
        if (detection.Prepare() != ZtaStatusOk) return ZtaStatusFail;
    }
    ZtaStatus status = detection.RunFor(1);
    if (status == ZtaStatusFail) detection.Abort();
    return status;
}
```

Read the new boxes only on `ZtaStatusOk`. On `ZtaStatusPending`, keep the previous boxes for the preview and call `advanceDetection` again. See the [camera application](../SW/src/vision_ai.cpp) for a complete loop.

<a id="39-graphabort"></a>

#### 2.4.4 Cancelling a running graph

For interactive use, replace `RunUntilCompletion()` with repeated calls to `Run(40)` while the result is `ZtaStatusPending`. Check for cancellation between calls. To stream a reply, read and clear `llm.m_output` after each call, including the final call. Use `llm.SetConsoleOutput(false)` if the application prints the text itself.

[Graph::Abort()](#2419-ztastatus-abort) waits for submitted hardware work and leaves the graph idle. Then clean up the interrupted node.

```cpp
// Cancel a reply and retain completed system and image tokens.
chat.Abort();
llm.Clear();
```

If cancellation interrupted the initial prompt processing, resubmit any system or image prompt that had not finished.

```cpp
// Cancel image encoding after llm.Reset() and resume text chat.
vision.Abort();
encoder.Reset();
llm.SystemPrompt("You are a helpful assistant");
```

Discard incomplete image output. Call `Prepare()` before the next run. The graph still contains its nodes.

<a id="3-vision-stack"></a>

## 3. Graph nodes

Use the same [graph lifecycle](#24-graph) for every node. Create the nodes, add them in execution order and check `Graph::Verify()`. Call `Prepare()` before each run. Read the results after the graph completes. Keep the node and tensor objects alive for the lifetime of the graph.

Where a constructor and `Create()` accept the same arguments, choose either the constructor or a default constructor followed by `Create()`. Check each `ZtaStatus` return for `ZtaStatusOk` before continuing. Image dimensions below use `C` for channels, `H` for height and `W` for width. Planar tensors use `TensorFormatSplit`.

### 3.1 GraphNodeCanny

[GraphNodeCanny](../SW/apps/canny/canny.h) finds edges by comparing gradient magnitudes with two thresholds.

#### 3.1.1 Class interface

```cpp
GraphNodeCanny(TENSOR *input, TENSOR *output);
ZtaStatus Create(TENSOR *input, TENSOR *output);
void SetThreshold(int _loThreshold, int _hiThreshold);
void GetThreshold(int *_loThreshold, int *_hiThreshold);
```

#### 3.1.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | UINT8 monochrome image of shape `[1, H, W]` with object type `TensorObjTypeMonochromeSingleChannel`. |
| `_loThreshold` in `SetThreshold` | Lower gradient threshold. The default is 81. |
| `_hiThreshold` in `SetThreshold` | Upper gradient threshold. The default is 163. |

#### 3.1.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | UINT8 edge map of shape `[1, H, W]` with one monochrome channel. |
| `_loThreshold`, `_hiThreshold` in `GetThreshold` | Pointers that receive the current thresholds. |

### 3.2 GraphNodeColorAndReshape

[GraphNodeColorAndReshape](../SW/apps/color/color.h) copies a source rectangle into a destination image and converts the color order, layout and data type. Use [GraphNodeResize](#36-graphnoderesize) for scaling.

#### 3.2.1 Class interface

```cpp
GraphNodeColorAndReshape(TENSOR *input, TENSOR *output,
    TensorObjType _dstColorSpace, TensorFormat _dstFormat, TensorDataType _dstDataType,
    int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0,
    int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0);
ZtaStatus Create(TENSOR *input, TENSOR *output,
    TensorObjType dstColorSpace, TensorFormat _dstFormat, TensorDataType _dstDataType,
    int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0,
    int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0);
```

#### 3.2.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | UINT8 RGB, BGR or monochrome image. Packed YUYV input uses one channel of 16-bit values and requires RGB or BGR output. |
| `dstColorSpace` | Output object type. Choose RGB, BGR, three-channel monochrome or single-channel monochrome. |
| `_dstFormat` | Planar or interleaved storage. Single-channel output always uses `TensorFormatSplit`. |
| `_dstDataType` | Use `TensorDataTypeUint8` for the detector or `TensorDataTypeInt8` for the vision encoder. |
| `clip_x`, `clip_y` | Upper-left pixel of the source rectangle. |
| `clip_w`, `clip_h` | Source rectangle size. Zero selects the corresponding input dimension. |
| `dst_x`, `dst_y` | Upper-left pixel at which to place the rectangle in the output. |
| `dst_w`, `dst_h` | Output canvas dimensions. Zero selects the corresponding clip dimension. |

#### 3.2.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | Image of shape `[C, dst_h, dst_w]`. Single-channel monochrome uses `C = 1`. The other supported output types use `C = 3`. |

### 3.3 GraphNodeGaussian

[GraphNodeGaussian](../SW/apps/gaussian/gaussian.h) smooths an image with a Gaussian filter.

#### 3.3.1 Class interface

```cpp
GraphNodeGaussian(TENSOR *input, TENSOR *output);
ZtaStatus Create(TENSOR *input, TENSOR *output);
void SetSigma(float _sigma);
float GetSigma();
```

#### 3.3.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | For `Create`, a planar UINT8 image of shape `[C, H, W]`. For `CreateCropRGB`, an interleaved RGB UINT8 image. |
| `_sigma` | Standard deviation of the Gaussian filter. The initial value is approximately 0.841. |

#### 3.3.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | Planar UINT8 image with the same dimensions and object type as `input`. |
| `GetSigma()` | Current standard deviation. |

### 3.4 GraphNodeHarris

[GraphNodeHarris](../SW/apps/harris/harris.h) computes a corner response for each pixel.

#### 3.4.1 Class interface

```cpp
GraphNodeHarris(TENSOR *input, TENSOR *output);
ZtaStatus Create(TENSOR *input, TENSOR *output);
```

#### 3.4.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | UINT8 monochrome image of shape `[1, H, W]` with object type `TensorObjTypeMonochromeSingleChannel`. |

#### 3.4.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | INT16 corner scores of shape `[H, W]`. A zero indicates no detected corner at that location. |

### 3.5 GraphNodeOpticalFlow

[GraphNodeOpticalFlow](../SW/apps/of/of.h) estimates motion between consecutive images. The node alternates between two frame buffers. Write each new frame through the current input tensor and use the results from the second frame onward.

#### 3.5.1 Class interface

```cpp
GraphNodeOpticalFlow(TENSOR *input1, TENSOR *x_gradient,
    TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect,
    TENSOR *y_vect, TENSOR *display);
ZtaStatus Create(TENSOR *input1, TENSOR *x_gradient,
    TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect,
    TENSOR *y_vect, TENSOR *display);
```

#### 3.5.2 Input parameters

| Name | Description |
| --- | --- |
| `input1` | Current single-channel UINT8 monochrome frame, shape `[1, H, W]`. The node retains the previous frame. |

#### 3.5.3 Output parameters

| Name | Description |
| --- | --- |
| `x_gradient`, `y_gradient` | Horizontal and vertical spatial gradients, each INT16 `[H, W]`. |
| `t_gradient` | Temporal gradient, INT16 `[H, W]`. |
| `x_vect`, `y_vect` | Horizontal and vertical motion components, each INT16 `[H, W]`. |
| `display` | Required output tensor for the planar UINT8 RGB motion image `[3, H, W]`. Pass a valid tensor even when the application only uses the vectors. |

### 3.6 GraphNodeResize

[GraphNodeResize](../SW/apps/resize/resize.h) resamples each image channel to the requested width and height.

#### 3.6.1 Class interface

```cpp
GraphNodeResize(TENSOR *input, TENSOR *output, int w, int h);
ZtaStatus Create(TENSOR *input, TENSOR *output, int w, int h);
bool CreateCropRGB(TENSOR *input, TENSOR *output, int x, int y,
                   int w, int h, int dw, int dh);
```

`CreateCropRGB` takes an interleaved RGB UINT8 frame, a source rectangle
`(x, y, w, h)` and the destination dimensions `dw` and `dh`. It returns
`true` when the accelerator can crop, split and resize in one node. On PC Sim
or for unsupported geometry it returns `false`. Then use
[GraphNodeColorAndReshape](#32-graphnodecolorandreshape) and planar `Create`
as in the [classifier example](#3102-build-the-camera-graph).

#### 3.6.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | For `Create`, a planar UINT8 image of shape `[C, H, W]`. For `CreateCropRGB`, an interleaved RGB UINT8 image. |
| `w`, `h` | Output dimensions for `Create`. Source rectangle dimensions for `CreateCropRGB`. |

#### 3.6.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | Planar UINT8 image. The shape is `[C, h, w]` for `Create` and `[3, dh, dw]` for `CreateCropRGB`. `Verify()` checks the scaling ratio. |

### 3.7 GraphNodeVisionEncoder

[GraphNodeVisionEncoder](../SW/apps/llm/vision_encoder.h) converts one SmolVLM2 frame into image tokens for [GraphNodeLLM](#38-graphnodellm). It divides the image into 16 × 16 patches and combines each 4 × 4 group of processed patches into one vector.

#### 3.7.1 Class interface

```cpp
ZtaStatus Create(TENSOR *image, TENSOR *visionTokens,
                 int imageWidth=512, int imageHeight=512);
ZtaStatus Open(const char *checkpoint);
void Clear();
void Reset();
void Close();
```

#### 3.7.2 Input parameters

| Name | Description |
| --- | --- |
| `image` | Planar INT8 RGB tensor `[3, imageHeight, imageWidth]`. Set each channel to `max(-127, pixel - 128)`. [GraphNodeColorAndReshape](#32-graphnodecolorandreshape) can prepare the input. |
| `imageWidth`, `imageHeight` | Both 512 or both 256. Choose them before `Open()`. Close the model before changing the dimensions. |
| `checkpoint` | Model ID `"SMOLVLM2"`. |

#### 3.7.3 Output parameters

| Name | Description |
| --- | --- |
| `visionTokens` | Caller-owned FP32 tensor. A 512 × 512 image produces `[64, 576]`. A 256 × 256 image produces `[16, 576]`. `Verify()` allocates missing storage or checks the existing buffer. |
| `Create()`, `Open()` | Check for `ZtaStatusOk` after binding the tensors and again after loading the weights. |

#### 3.7.4 Encode a frame

```cpp
// image is a preprocessed 512 x 512 frame.
TENSOR tokens;
GraphNodeVisionEncoder encoder;
Graph vision;
if (encoder.Create(&image, &tokens) != ZtaStatusOk) return ZtaStatusFail;
if (encoder.Open("SMOLVLM2") != ZtaStatusOk) return ZtaStatusFail;
vision.Add(&encoder);
if (vision.Verify() != ZtaStatusOk) return ZtaStatusFail;
```

Read the tokens after successful graph completion. `Clear()` rewinds execution. `Reset()` releases the working memory while keeping the model and output tokens. `Close()` also unloads the model. See the [two-graph example](#384-asking-about-a-frame) for the execution sequence.

### 3.8 GraphNodeLLM

[GraphNodeLLM](../SW/apps/llm/llm.h) generates text from a user prompt. Optional image tokens come from [GraphNodeVisionEncoder](#37-graphnodevisionencoder).

#### 3.8.1 Class interface

```cpp
ZtaStatus Create();
ZtaStatus Open(const char *checkpoint_path);
ZtaStatus SystemPrompt(const char *text);
ZtaStatus VisionPrompt(TENSOR *visionTokens);
ZtaStatus UserPrompt(const char *text);
ZtaStatus SetSamplingPolicyGreedy(int maxTokenResponse);
ZtaStatus SetSamplingPolicy(float temperature, float p, float min_p,
                            int k, int maxTokenResponse);
void SetConsoleOutput(bool enabled);
void Clear();
void Reset();
void Close();
```

#### 3.8.2 Input parameters

| Name | Description |
| --- | --- |
| `checkpoint_path` | Model ID `"SMOLVLM2"`. The encoder and decoder share one loaded file. |
| `text` in `SystemPrompt` | Initial instructions. This prompt does not request an answer. |
| `visionTokens` | Optional planar FP32 tensor `[V, 576]` from the encoder. Keep the tensor and its buffer valid through the first answer. |
| `text` in `UserPrompt` | The question or instruction that requests a reply. |
| `maxTokenResponse` | Maximum number of response tokens. Greedy sampling chooses the highest-scoring token at each step. |
| `temperature`, `p`, `min_p`, `k` | Sampling temperature, cumulative probability, minimum probability and candidate count. Use positive temperature, `p` between 0 and 1 and `k` between 1 and 100. |
| `enabled` | Set to `false` if the application displays generated text itself. |

#### 3.8.3 Output parameters

| Name | Description |
| --- | --- |
| `m_output` | Generated text as a `std::string`. Copy or consume it before calling `Clear()`. For streaming, consume and clear the string after each `Run()`, including the last. |
| `ZtaStatus` | Check each setup and prompt call for `ZtaStatusOk` before continuing. The graph produces the reply during execution. |

<a id="381-asking-about-a-frame"></a>

#### 3.8.4 Asking about a frame

Create the language graph once. The example uses `vision`, `encoder` and `tokens` from [the encoder example](#374-encode-a-frame).

```cpp
GraphNodeLLM llm;
Graph chat;
if (llm.Create() != ZtaStatusOk) return ZtaStatusFail;
if (llm.Open("SMOLVLM2") != ZtaStatusOk) return ZtaStatusFail;
if (llm.SetSamplingPolicyGreedy(40) != ZtaStatusOk) return ZtaStatusFail;
chat.Add(&llm);
if (chat.Verify() != ZtaStatusOk) return ZtaStatusFail;
```

For each new frame, release the decoder workspace before running the encoder. This lets the two nodes reuse memory. For text-only chat, start with `SystemPrompt()` and omit `VisionPrompt()`.

```cpp
llm.Reset();
if (vision.Prepare() != ZtaStatusOk) return ZtaStatusFail;
if (vision.RunUntilCompletion() != ZtaStatusOk) return ZtaStatusFail;
encoder.Reset();

if (llm.SystemPrompt("You are a helpful assistant") != ZtaStatusOk) return ZtaStatusFail;
if (llm.VisionPrompt(&tokens) != ZtaStatusOk) return ZtaStatusFail;
if (llm.UserPrompt("What do you see?") != ZtaStatusOk) return ZtaStatusFail;
if (chat.Prepare() != ZtaStatusOk) return ZtaStatusFail;
if (chat.RunUntilCompletion() != ZtaStatusOk) return ZtaStatusFail;
std::string answer = llm.m_output;
llm.Clear();
```

Submit the prompts in order before running the graph. A new `VisionPrompt()` replaces the previous image and dialogue while preserving the system prompt. To ask an independent question about the same image after `Clear()`, resume at `UserPrompt()`.

| Method | Effect |
| --- | --- |
| `Clear()` | Keeps working memory and the completed system and image entries in the key/value cache. Discards dialogue, queued prompts, staged input and unread output. |
| `Reset()` | Keeps weights and tokenizer. Frees working memory and clears context. Submit the system prompt again. |
| `Close()` | Releases the model, tokenizer and working memory. |

### 3.9 GraphNodeEqualize

[GraphNodeEqualize](../SW/apps/equalize/equalize.h) adjusts contrast using the histogram of the previous frame. The first run collects the histogram. Set a custom contrast after verification.

#### 3.9.1 Class interface

```cpp
GraphNodeEqualize(TENSOR *input, TENSOR *output);
ZtaStatus Create(TENSOR *input, TENSOR *output);
void SetContrast(float _contrast);
float GetContrast();
```

#### 3.9.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | For `Create`, a planar UINT8 image of shape `[C, H, W]`. For `CreateCropRGB`, an interleaved RGB UINT8 image. |
| `_contrast` | Histogram clipping factor. `Verify()` sets it to 2.0. Use zero to disable the correction. |

#### 3.9.3 Output parameters

| Name | Description |
| --- | --- |
| `output` | Planar UINT8 image with the same dimensions and object type as `input`. |
| `GetContrast()` | Current clipping factor. |

### 3.10 Image classification

<a id="314-graphnodeclassification"></a>
<a id="47-create-and-run-mobilenetv3"></a>

[GraphNodeClassification](../SW/apps/cnn/classification.h) uses **MobileNetV3-Small** to classify one image. It returns the five most likely labels among 1,000 ImageNet classes. Use it when you want to identify the main subject of a crop.

[Quick Start · Generate the model in VS Code](GettingStarted.md#model-tab)

#### 3.10.1 GraphNodeClassification

```cpp
struct Prediction { int id; float score; const char *label; };
static constexpr int TopK = 5;
ZtaStatus Create(TENSOR *input, const char *id = "MOBILENETV3");
int Size() const;
const Prediction &Result(int rank) const;
```

| Call | How to use it |
| --- | --- |
| `Create(&input)` | Load the default `"MOBILENETV3"` model once. Supply a tensor that will hold planar RGB UINT8 samples in R, G, B order. |
| `Size()` | Read the input width and height after `Create` succeeds. For MobileNetV3-Small the shape is `[3, 224, 224]`. |
| `Result(rank)` | Read ranks 0 through 4 after the graph finishes. Each prediction contains a zero-based class ID, a label and a probability between 0 and 1. Rank 0 is the best match. |

The probabilities are computed over all 1,000 classes, so the top five can add up to less than one. Each new result replaces the previous predictions. Copy the label text if it needs to outlive the classifier.

#### 3.10.2 Build the camera graph

<a id="3142-build-the-camera-graph"></a>

For a 640 × 480 interleaved RGB frame, take seven eighths of the shorter
side. The resulting 420 × 420 square begins at `(110, 30)`. Center cropping
preserves the aspect ratio. The FPGA can split the channels during the
horizontal resize pass, saving the intermediate square. PC Sim uses the
two-node reference path. Both supply the same planar input to the classifier.

The following C++ example keeps the graph and model alive between frames.
Call `create(frame)` once with the camera tensor, then call `runFrame()`
after each new image is available. Keep `frame` alive and its pixels stable
until the graph finishes. If the application already owns a planar
224 × 224 RGB tensor, pass it straight to `classifier.Create` and add only
the classifier to the graph.

```cpp
#include "apps/cnn/classification.h"
#include "apps/color/color.h"
#include "apps/resize/resize.h"
#include <cstdio>

struct ClassifierView {
    TENSOR square, input;
    GraphNodeColorAndReshape crop;
    GraphNodeResize resize;
    GraphNodeClassification classifier;
    Graph graph;

    ZtaStatus create(TENSOR &frame) {
        if (classifier.Create(&input) != ZtaStatusOk) return ZtaStatusFail;
        const int side = classifier.Size();
        if (!resize.CreateCropRGB(&frame, &input, 110, 30, 420, 420, side, side)) {
            if (crop.Create(&frame, &square, TensorObjTypeRGB, TensorFormatSplit,
                            TensorDataTypeUint8, 110, 30, 420, 420) != ZtaStatusOk)
                return ZtaStatusFail;
            if (resize.Create(&square, &input, side, side) != ZtaStatusOk)
                return ZtaStatusFail;
            graph.Add(&crop);
        }
        graph.Add(&resize);
        graph.Add(&classifier);
        return graph.Verify();
    }

    ZtaStatus runFrame() {
        if (graph.Prepare() != ZtaStatusOk) return ZtaStatusFail;
        if (graph.RunUntilCompletion() != ZtaStatusOk) {
            graph.Abort();
            return ZtaStatusFail;
        }
        for (int rank = 0; rank < classifier.TopK; ++rank) {
            const auto &p = classifier.Result(rank);
            std::printf("%d  %s  %d%%\n", p.id, p.label, int(p.score * 100 + 0.5f));
        }
        return ZtaStatusOk;
    }
};
```

For a live preview, see the [camera application](../SW/src/vision_ai.cpp) or the [MicroPython classifier](../micropython/MicropythonUserGuide.md#127-graphnodeimageclassifierinput).

### 3.11 Object detection

<a id="311-graphnodeyolo"></a>

[GraphNodeYolo](../SW/apps/cnn/yolo.h) uses **YOLOv10n** to locate and label objects in a frame. It returns a box, a COCO class and a confidence score for each detection. In MicroPython, use [GraphNodeObjectDetection](../micropython/MicropythonUserGuide.md#128-graphnodeobjectdetectioninput).

[Quick Start · Generate the model in VS Code](GettingStarted.md#model-tab)

#### 3.11.1 GraphNodeYolo

```cpp
struct Detection { int id; float score, x1, y1, x2, y2; };
ZtaStatus Create(TENSOR *input, const char *id = "YOLOV10");
int Size() const;
int Count() const;
const Detection &Result(int i) const;
static const char *Label(int id);
```

| Call | How to use it |
| --- | --- |
| `Create(&input)` | Load the default `"YOLOV10"` model once. Supply a tensor for planar RGB UINT8 samples. |
| `Size()` | Read the required side length. The default model takes `[3, 320, 320]`. |
| `Count()` | Read the number of detections after the graph finishes, from zero to four. |
| `Result(i)` | For `0 <= i < Count()`, read the class ID, confidence and normalized corners `(x1, y1)` and `(x2, y2)`. Copy results that you need to keep across frames. |
| `Label(id)` | Convert the class ID to a COCO label. |

#### 3.11.2 Run the detector

<a id="3114-run-the-detector"></a>
<a id="46-run-yolov10n-from-c"></a>

Pass the full interleaved RGB camera frame to `create(frame)` once. Call `runFrame()` for each new image. Keeping the full field of view lets you draw detections directly on the original preview.

```cpp
#include "apps/cnn/yolo.h"
#include "apps/color/color.h"
#include "apps/resize/resize.h"
#include <cstdio>

struct DetectorView {
    TENSOR rgb, input;
    GraphNodeColorAndReshape color;
    GraphNodeResize resize;
    GraphNodeYolo detector;
    Graph graph;

    ZtaStatus create(TENSOR &frame) {
        if (detector.Create(&input) != ZtaStatusOk) return ZtaStatusFail;
        const int side = detector.Size();
        if (color.Create(&frame, &rgb, TensorObjTypeRGB, TensorFormatSplit,
                         TensorDataTypeUint8) != ZtaStatusOk)
            return ZtaStatusFail;
        if (resize.Create(&rgb, &input, side, side) != ZtaStatusOk)
            return ZtaStatusFail;
        graph.Add(&color);
        graph.Add(&resize);
        graph.Add(&detector);
        return graph.Verify();
    }

    ZtaStatus runFrame() {
        if (graph.Prepare() != ZtaStatusOk) return ZtaStatusFail;
        if (graph.RunUntilCompletion() != ZtaStatusOk) {
            graph.Abort();
            return ZtaStatusFail;
        }
        for (int i = 0; i < detector.Count(); ++i) {
            const auto &box = detector.Result(i);
            std::printf("%s  %d%%\n", detector.Label(box.id),
                        int(box.score * 100 + 0.5f));
        }
        return ZtaStatusOk;
    }
};
```

To draw the box, multiply each x coordinate by the preview width and each y coordinate by its height. Clip the results to valid pixels. For a 640 × 480 preview, the last pixel is `(639, 479)`.
