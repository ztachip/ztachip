[&#8592; Home](index.md)

# ZTACHIP VisionAI Programmer’s Guide

[MobileNetV3](#47-create-and-run-mobilenetv3) · [Graph nodes](#3-graph-nodes) · [Model files](#41-choose-the-model-files) · [Troubleshooting](#45-install-and-verify-models)

**After a fresh checkout, generate the models again.** Use [ZTA Control → Model](GettingStarted.md#model-tab) or [Make](#41-choose-the-model-files). For FPGA, copy the new files to the TFTP folder served at `10.10.10.10`.

<details>
<summary><b>Contents</b></summary>

- [1. Introduction](#1-introduction)
- [2. Graph framework](#2-graph-framework)
  - [2.1 Graph structure](#21-graph-structure)
  - [2.2 TENSOR](#22-tensor)
    - [2.2.1 Class Interface](#221-class-interface)
    - [2.2.2 Data Types](#222-data-types)
  - [2.3 GraphNode Class](#23-graphnode-class)
    - [2.3.1 Class Interface](#231-class-interface)
    - [2.3.2 Example of implementing a graph node.](#232-example-of-implementing-a-graph-node)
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
  - [3.10 GraphNodeCNN](#310-graphnodecnn)
  - [3.11 GraphNodeYolo](#311-graphnodeyolo)
  - [3.12 NeuralNet](#312-neuralnet)
  - [3.13 TfliteNn](#313-tflitenn)
  - [3.14 GraphNodeClassification](#314-graphnodeclassification)
    - [3.14.1 Class interface](#3141-class-interface)
    - [3.14.2 Build the camera graph](#3142-build-the-camera-graph)
    - [3.14.3 Where inference runs](#3143-where-inference-runs)
- [4. Model files](#4-model-files)
  - [4.1 Choose the model files](#41-choose-the-model-files)
  - [4.2 Create a YOLOv10n model](#42-create-a-yolov10n-model)
  - [4.3 Create SmolVLM2 models](#43-create-smolvlm2-models)
  - [4.4 Upgrade existing models](#44-upgrade-existing-models)
  - [4.5 Install and verify models](#45-install-and-verify-models)
  - [4.6 Add a model](#46-add-a-model)
  - [4.7 Create and run MobileNetV3](#47-create-and-run-mobilenetv3)

</details>

## 1. Introduction

A graph connects camera input, image processing and inference. PC Sim runs the reference kernels on the host. The board runs the accelerated kernels. Both use the same graph and model IDs.

Start with the [MobileNetV3 classifier](#47-create-and-run-mobilenetv3), the [YOLOv10n detector](#3114-run-the-detector) or the [MicroPython examples](../micropython/MicropythonUserGuide.md#128-graphnodeobjectdetectioninput).

## 2. Graph framework

| Class | Role |
| --- | --- |
| [TENSOR](#22-tensor) | Holds an input, an intermediate result or an output. |
| [GraphNode](#23-graphnode-class) | Reads input tensors and produces results for the next node or the application. |
| [Graph](#24-graph) | Runs the nodes in the order you add them. |

### 2.1 Graph structure

Connect nodes by passing the same tensor as one node’s output and the next node’s input.

![Main objects of a Graph](assets/visionai-graph-objects.svg)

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

### 2.3 GraphNode Class

This is a class template with virtual functions to be implemented by a derived class.

Objects with GraphNode as base class are the execution units of a graph.

ztachip acceleration functions implemented by corresponding tensor programs and pcore programs are encapsulated within a derived class of GraphNode.

#### 2.3.1 Class Interface

##### 2.3.1.1 GraphNode()

Default constructor

##### 2.3.1.2 ZtaStatus Verify()

This is a virtual function to be implemented by a derived class.

The derived class verifies the integrity of this graph node and performs any necessary initialization required before the start of execution.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

<a id="2313-ztastatus-executeint-queuebool-stepmode"></a>

##### 2.3.1.3 ZtaStatus Execute(int queue,int timeout)

This is a virtual function to be implemented by a derived class.

The derived class perform the execution associated with this node.

Input

| Name | Description |
| --- | --- |
| queue | Unique graph queue ID. Pass it to `GetJobId()` to track hardware completion. |
| timeout | Time budget in milliseconds. Return `ZtaStatusPending` to resume work on the next call. `RunUntilCompletion()` passes −1. |

Output:

- ZtaStatusOk if processing is completed successfully.
- ZtaStatusPending if processing is successful but not fully completed. More processing is still required.
- ZtaStatusFail if errors are encountered.

##### 2.3.1.4 uint32_t GetJobId(int queue)

Generate a unique job id for a tensor program execution.

Refer to [1] on how tensor program would use this job-id.

Example in [1] shows that tensor program is waiting for the completion of the task by waiting for the notification message from ztachip about the completion of job-id. However, when tensor program is called from within a graph framework, tensor program must not wait for the completion message since this is done by graph framework instead.

Input

| Name | Description |
| --- | --- |
| queue | Queue ID passed to `Execute()` by the graph. |

Output:

Unique job id for a tensor processing task.

#### 2.3.2 Example of implementing a graph node.

Below is an example that shows how a new graph node is implemented.

GraphNode primary function is to provide wrapper functions for a tensor program so that tensor program can be invoked as part of a graph execution.

```c
// Declare a new graph node. It is derived from GraphNode
class MyGraphNode : public GraphNode {
   MyGraphNode();
   ~MyGraphNode();
   ZtaStatus Create(TENSOR *in,TENSOR *out);
   ZtaStatus Prepare() {}
   ZtaStatus Verify() {}
   ZtaStatus Execute(int queue,int timeout);
private:
   TENSOR *m_in;
   TENSOR *m_out;
}

// Initialize this node.
ZtaStatus MyGraphNode ::Create(TENSOR *in,TENSOR *out) {
   // In this example, output tensor has same format as input tensor
   m_in=in;
   m_out=out;
   m_out->Clone(m_in);
   return ZtaStatusOk;
}
// Verify this node.
ZtaStatus MyGraphNode ::Verify() {
   return ZtaStatusOk;
}
// Prepare for new execution run.
ZtaStatus MyGraphNode ::Prepare() {
   return ZtaStatusOk;
}

// Execute this node
ZtaStatus MyGraphNode::Execute(int queue,int timeout) {
   // Get a job id and run the tensor program
   my_tensor_program(GetJobId(queue),
                    (uint8_t *)m_in->GetBuf(),
                    (uint8_t *)m_out->GetBuf(),
                    m_in->GetBufLen());
   return ZtaStatusOk;
}
```

### 2.4 Graph

Object of this class implements a flow of execution of multiple steps with each step are performed by a graph node.

A graph schedules nodes in the order they were added. The caller owns the nodes and must keep them alive while the graph uses them.

There can be multiple instances of Graph objects with each instance performing a separate task.

#### 2.4.1 Class Interface

##### 2.4.1.1 Graph()

Default constructor of this class

##### 2.4.1.2 ZtaStatus Clear()

Reset the graph by clearing all the nodes.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.3 ZtaStatus Add(GraphNode *node)

Add a graph node to the end of the graph.

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

##### 2.4.1.4 ZtaStatus Verify()

Verify the integrity of the graph.

Graph will then call Verify function of each node in the graph.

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

Example below shows how a single graph is created and executed.

```c
// Declare graph,node and tensor objects
Graph graph;
Task1GraphNode node1;
Task2GraphNode node2;
TENSOR tensor_input,tensor_output,tensor_temp;

// Initialize tensor_input dimension and content from a bitmap image
tensor_input.CreateWithBitmap("bitmap.bmp");

// Initialize and attach graph nodes to the graph
// node1 executes first, then node1 passes its output to node2 via tensor_temp,
// then node2 is the final stage of the graph.
// input to the graph is the tensor_input.
// output of the graph is the tensor_output.
node1.Create(&tensor_input,&tensor_temp);
node2.Create(&tensor_temp,&tensor_output);
graph.Add(&node1);
graph.Add(&node2);

// Verify the graph
graph.Verify();

// Prepare for execution
graph.Prepare();

// Execute the graph till completion
graph.RunUntilCompletion();

// Done. Result is now in tensor_output
```

#### 2.4.3 Example running multiple graphs

Example below shows how to create and execute multiple graphs simultaneously

This is like previous example except that there are 2 instances of the graph.

```c
// Declare graph,node and tensor objects
Graph graph[2];
Task1GraphNode node1;
Task2GraphNode node2;
Task3GraphNode node3;
Task4GraphNode node4;
TENSOR tensor_input[2],tensor_output[2],tensor_temp[2];

// Initialize tensor_input dimension and content from a bitmap image
tensor_input[0].CreateWithBitmap("bitmap1.bmp");
tensor_input[1].CreateWithBitmap("bitmap2.bmp");

// Create first graph
node1.Create(&tensor_input[0],&tensor_temp[0]);
node2.Create(&tensor_temp[0],&tensor_output[0]);
graph[0].Add(&node1);
graph[0].Add(&node2);
graph[0].Verify();
graph[0].Prepare();

// Create second graph
node3.Create(&tensor_input[1],&tensor_temp[1]);
node4.Create(&tensor_temp[1],&tensor_output[1]);
graph[1].Add(&node3);
graph[1].Add(&node4);
graph[1].Verify();
graph[1].Prepare();

// Alternate between graphs with a 10 ms budget per call.
while(graph[0].IsRunning() || graph[1].IsRunning()) {
   if(graph[0].IsRunning())
      graph[0].RunFor(10);
   if(graph[1].IsRunning())
      graph[1].RunFor(10);
}
// Done. Result are now in tensor_output[0] and tensor_output[1]
```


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
as in the [classifier example](#3142-build-the-camera-graph).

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
| `checkpoint` | Model ID `"SMOLVLM2"`. [Prepare the files](#41-choose-the-model-files) before opening the model. |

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

### 3.10 GraphNodeCNN

[GraphNodeCNN](../SW/apps/cnn/cnn.h) is the abstract base class for CNN nodes. It validates the graph, maps the weights, allocates the workspace and runs the operators. Use [GraphNodeClassification](#314-graphnodeclassification) for whole-image labels or [GraphNodeYolo](#311-graphnodeyolo) for boxes. Both use the same convolution scheduler.

#### 3.10.1 Class interface

```cpp
int Size() const;
// Protected interface for a derived node
ZtaStatus Load(TENSOR *input, const char *id, const char *name,
               const char *component, uint32_t maxBytes);
virtual bool ReadMetadata(cnn::Model &m);
virtual bool Configure(cnn::Model &m);
virtual ZtaStatus RunCustom(int queue, unsigned layer, unsigned step);
virtual void Decode(int queue) = 0;
```

#### 3.10.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | Planar RGB UINT8 tensor. By verification its shape must be `[3, Size(), Size()]`. |
| `id` | Uppercase model folder name without a path or file extension. |
| `name`, `component` | Expected ZUF family and component. The derived node supplies these in its `Create()` method. |
| `maxBytes` | Upper bound on the model file size in bytes. |
| `m` | Shared model state. Read the metadata and check the output tensors and supported operators before allocation. |
| `queue`, `layer`, `step` | Execution queue, operator index and current slice of a custom operation. |

#### 3.10.3 Output parameters

| Name | Description |
| --- | --- |
| `Load()` | Returns `ZtaStatusOk` when the validated model is ready. A failed load can be retried. |
| `Size()` | Side length in pixels, or zero before loading. |
| `Decode()` | The derived node reads the live output tensors and publishes the result in its own interface. |

### 3.11 GraphNodeYolo

[GraphNodeYolo](../SW/apps/cnn/yolo.h) detects objects with YOLOv10n. It supplies the expected `YOLOv10/detection` identity, validates the detection heads, runs YOLO attention and decodes boxes. MicroPython exposes this node as [GraphNodeObjectDetection](../micropython/MicropythonUserGuide.md#128-graphnodeobjectdetectioninput).

#### 3.11.1 Class interface

```cpp
ZtaStatus Create(TENSOR *input, const char *id = "YOLOV10");
int Size() const;
int Count() const;
const Detection &Result(int i) const;
static const char *Label(int id);
```

#### 3.11.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | Planar RGB UINT8 image `[3, Size(), Size()]`. A resize node can populate this tensor before detection. |
| `id` in `Create` | Model ID. The default `"YOLOV10"` selects the [YOLOv10n file](#42-create-a-yolov10n-model). |
| `i` | Zero-based result index. Use `0 <= i < Count()`. |
| `id` in `Label` | Class number from a detection. |

#### 3.11.3 Output parameters

| Name | Description |
| --- | --- |
| `Create()` | Returns `ZtaStatusOk` when the selected model passes the detector checks. |
| `Size()` | Model input width and height, in pixels. The default model uses 320. |
| `Count()` | Number of detections after a completed frame, from zero to four. |
| `Result(i)` | Reference to a detection with class `id`, confidence `score` and normalized corners `x1, y1, x2, y2`. Copy the result before the next frame if needed. |
| `Label(id)` | COCO class name. |

<a id="46-run-yolov10n-from-c"></a>

#### 3.11.4 Run the detector

The [camera demo](../SW/src/vision_ai.cpp) creates the detector first to read its resolution. Add the resize node first in execution order. In this example `rgb` is a planar RGB UINT8 tensor from [GraphNodeColorAndReshape](#32-graphnodecolorandreshape).

```cpp
TENSOR input;
GraphNodeResize resize;
GraphNodeYolo detector;
Graph graph;
if (detector.Create(&input, "YOLOV10") != ZtaStatusOk) return ZtaStatusFail;
int side = detector.Size();
if (resize.Create(&rgb, &input, side, side) != ZtaStatusOk) return ZtaStatusFail;
graph.Add(&resize);
graph.Add(&detector);
if (graph.Verify() != ZtaStatusOk) return ZtaStatusFail;

// Repeat this part after each new frame.
if (graph.Prepare() != ZtaStatusOk) return ZtaStatusFail;
if (graph.RunUntilCompletion() != ZtaStatusOk) return ZtaStatusFail;
for (int i = 0; i < detector.Count(); ++i) {
    const auto &box = detector.Result(i);
    printf("%s %.3f\n", detector.Label(box.id), box.score);
}
```

Multiply each x coordinate by the display width and each y coordinate by its height, then clip to valid pixels. The one-to-one detection head needs no separate non-maximum suppression step.

### 3.12 NeuralNet

[NeuralNet](../SW/apps/nn/nn.h) is the graph node base for the existing [TfliteNn](#313-tflitenn) loader. A loader binds the tensors before it creates the network layers.

#### 3.12.1 Class interface

```cpp
ZtaStatus LoadBegin(TENSOR *input, std::vector<TENSOR *> &_output);
ZtaStatus LoadEnd();
bool IsRunning();
ZtaStatus Unload();
```

#### 3.12.2 Input parameters

| Name | Description |
| --- | --- |
| `input` | Input tensor bound to the network. Its layout and size must match the loaded model. |

#### 3.12.3 Output parameters

| Name | Description |
| --- | --- |
| `_output` | Vector of destination tensor pointers in model output order. Keep the tensor objects alive while the graph uses them. |
| `LoadBegin()`, `LoadEnd()` | Status of binding and finishing network initialization. |
| `IsRunning()` | True while the node has an active execution step. |
| `Unload()` | Status of releasing the loaded network. |

<a id="48-tflitenn"></a>

### 3.13 TfliteNn

[TfliteNn](../SW/apps/nn/tf.h) runs supported existing TensorFlow Lite graphs. It accepts a TensorFlow Lite filename. The current detector uses [GraphNodeYolo](#311-graphnodeyolo).

#### 3.13.1 Class interface

```cpp
ZtaStatus Create(const char *fname, TENSOR *_input, int numOutput, ...);
ZtaStatus Verify();
ZtaStatus Unload();
```

#### 3.13.2 Input parameters

| Name | Description |
| --- | --- |
| `fname` | Path to a readable `.tflite` file. |
| `_input` | Input tensor matching the model. |
| `numOutput` | Number of destination tensors that follow this argument. |

#### 3.13.3 Output parameters

| Name | Description |
| --- | --- |
| `...` | Exactly `numOutput` pointers of type `TENSOR *`, one for each output in model order. |
| `Create()` | Status of recording the filename and tensor bindings. The graph reads the file during verification. |
| `Verify()`, `Unload()` | Status of loading or releasing the model. |

### 3.14 GraphNodeClassification

[GraphNodeClassification](../SW/apps/cnn/classification.h) ranks the five most
likely ImageNet classes for a single crop. The current C++ adapter accepts
MobileNetV3-Small, width 1.0, with 224 × 224 RGB input. To try the bundled
camera application first, [generate the model and run the demo](#47-create-and-run-mobilenetv3).

#### 3.14.1 Class interface

```cpp
struct Prediction { int id; float score; const char *label; };
static constexpr int TopK = 5;
ZtaStatus Create(TENSOR *input, const char *id = "MOBILENETV3");
int Size() const;                       // Inherited from GraphNodeCNN
const Prediction &Result(int rank) const;
```

| Call | Contract |
| --- | --- |
| `Create` | Supply a live input tensor and the model ID without a path or extension. Load once per node. The node validates the `MobileNetV3/classification` identity, `small-1.0` variant, one 1 × 1 × 1000 output and 1,000 labels. |
| `Size` | Read the required side length after `Create` succeeds. The producer can allocate its output during graph verification. |
| `Verify` | The input must now be `TensorObjTypeRGB`, `TensorDataTypeUint8`, `TensorFormatSplit` with shape `[3,224,224]`. Pass unnormalized R, G and B planes in that order. |
| `Result(rank)` | Read ranks 0 through 4 after successful completion. Rank 0 wins. Class IDs are zero-based, and the lower ID wins an equal-logit tie. Scores are probabilities over all 1,000 classes. The five displayed scores need not sum to one. |

The next completed inference replaces the predictions. Labels point into the
resident model. Copy the label text if it must outlive the classifier.

#### 3.14.2 Build the camera graph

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

For live video, [vision_ai.cpp](../SW/src/vision_ai.cpp) calls `Prepare` once
per inference and advances the classifier graph with `Run(1)`. A pending
status lets it service the display between steps. When the camera and
display share a buffer, the demo waits for the first node's DMA reads to
finish before drawing over the frame. The direct display path adds one
capture interval to the preview.

#### 3.14.3 Where inference runs

1. **Pack the pixels.** [channel.m](../SW/apps/cnn/kernels/channel.m) applies
   three PCORE maps while reading the R, G and B planes. It writes interleaved
   signed bytes in NHWC order. Applying mean and scale in the application
   would normalize the image twice.
2. **Run the graph.** Gen1 executes 79 lowered operations, including
   depthwise convolutions, channel averaging, gates and the final projection.
   The RGB stem uses [four FPU maps in one batch](ztachip_programmer_guide.md#2541-four-maps-in-one-batch)
   for four groups of output channels. The packed YOLOv10n 3×3 path uses
   one curve per layer. Both paths share the same tensor kernels.
3. **Decode the logits.** The accelerator returns 1,000 signed INT8 logits.
   [Decode](../SW/apps/cnn/classification.cpp) ranks them on the host and
   sums 1,000 exponential lookups for the probability denominator. The node
   prepares the 256 possible logit differences once during `Create`.

<a id="4-ai-stack"></a>
<a id="4-ai-models-and-deployment"></a>

## 4. Model files

### 4.1 Choose the model files

Each ZUF contains a model’s settings and weights. The installer prepares the converters. Use [ZTA Control → Model](GettingStarted.md#model-tab) to generate all models or select one from the list. **Terminal** reports progress and the final result.

| Demo | Folder in `SW/models` | Model ID | PC Sim file | FPGA file |
| --- | --- | --- | --- | --- |
| Image classification (C++) | [mobilenetv3](#47-create-and-run-mobilenetv3) | `MOBILENETV3` | `MOBILENETV3.ZUF` | `MOBILENETV3.ZUF` |
| Object detection | [yolov10](#42-create-a-yolov10n-model) | `YOLOV10` | `YOLOV10.ZUF` | `YOLOV10.ZUF` |
| Text and visual chat | [smolVLM2](#43-create-smolvlm2-models) | `SMOLVLM2` | `SMOLVLM2_PC.ZUF` | `SMOLVLM2.ZUF` |

**Build from a terminal.** Run these commands to generate all models for both platforms.

```sh
cd ~/ztachip/SW/models
make all
```

**PC Sim** reads each folder’s `generated/` directory directly. Leave **Copy to TFTP** unchecked. For a PC-only build, use `make all TARGET=pc-sim`.

**FPGA** loads files from the TFTP server at `10.10.10.10`. In VS Code, check **Copy to TFTP** and choose the server folder before clicking **Generate**. To copy existing FPGA files without rebuilding, run the following in `SW/models` with your server folder.

```sh
make tftp MODEL=all TFTP_DIR="/path/to/tftp"
```

Use `make list-models` to see the exact folder names. For just one model, use `make MODEL=mobilenetv3`, `make MODEL=yolov10` or `make MODEL=smolVLM2`. Use the same `MODEL` value when copying. Pass the uppercase ID alone to the node.

### 4.2 Create a YOLOv10n model

```sh
cd ~/ztachip/SW/models/yolov10
make
```

The [converter](../SW/models/tools/cnn/README.md) downloads the pinned YOLOv10n ONNX export and COCO128 images, then calibrates and packs the model. The default is 320 × 320. Both targets use `generated/YOLOV10.ZUF`.

- Choose `make SIZE=256`, `make SIZE=320` or `make SIZE=640` to replace the detector. Copy the new file to TFTP for FPGA.
- Use `make check` to compare detections with ONNX Runtime on 64 images held out of calibration. This measures agreement with the source model.

### 4.3 Create SmolVLM2 models

```sh
cd ~/ztachip/SW/models/smolVLM2
make
```

The first build downloads about 1 GB. The encoder and language nodes share one file per platform. The FPGA uses packed weights and PC Sim needs row-major weights. Use `make TARGET=fpga` or `make TARGET=pc-sim` for a single platform.

See the [Makefile](../SW/models/smolVLM2/Makefile) for options and the [converter guide](../SW/models/tools/vlm/README.md) for local checkpoints and validation reports.

### 4.4 Upgrade existing models

Regenerate with **Generate** or `make all`. If you need to reuse earlier weights offline, follow the [YOLOv10n migration](../SW/models/tools/cnn/README.md#older-images) or [SmolVLM2 migration](../SW/models/tools/vlm/README.md#upgrade-earlier-files). Renaming a file leaves its layout unchanged.

### 4.5 Install and verify models

Restart the app after updating the files. If a model is missing or incompatible, the serial console and display identify it. The bare-metal demo advances after eight seconds. MicroPython returns to the prompt.

| What to check | Action |
| --- | --- |
| FPGA | Confirm the [FPGA files](#41-choose-the-model-files) are in the server folder. Check the requested filename in **ZTA Serial**. |
| PC Sim | The simulator tries `ID_PC.ZUF` first, then `ID.ZUF` if absent. Check `SW/models/<folder>/generated/` or the directory specified by `ZTA_MODELS`. |
| Wrong model or layout | Regenerate the selected model for the target. Copy it again for FPGA. The [ZUF inspector](../tools/zuf/README.md) shows the model identity. |
| Graph verification fails | Check the input type, dimensions and layout in the [node reference](#3-graph-nodes). |

<a id="47-add-a-model-family"></a>

### 4.6 Add a model

- Choose a unique folder name in `SW/models` using up to 63 letters, digits, underscores or hyphens. Names must also be unique in uppercase. Reserve `all`, `tool`, `tools` and the `_PC` suffix.
- Give the folder a `Makefile` with a default build target. Write `generated/ID.ZUF` and, for a separate PC layout, `generated/ID_PC.ZUF`. Both [Make](../SW/models/Makefile) and the Model tab discover the folder automatically.
- Reuse a converter in `SW/models/tools` when possible. For a new converter family, put its Python dependencies in the family’s `requirements.txt`. Use [zuf.py](../tools/zuf/README.md) to store the model name, component, schema, shapes and quantization settings.
- For a CNN, add a header and source alongside [cnn.h](../SW/apps/cnn/cnn.h). Derive the new class from [GraphNodeCNN](#310-graphnodecnn). Its `Create()` selects the model and its `Decode()` interprets the outputs. Override `Configure()` to validate model-specific requirements and `RunCustom()` for extra operators. Both application builds find the new source automatically.
- Check the PC output against the source model on the same inputs. Test a wrong identity and invalid layout. Verify accelerated kernels in Verilator before measuring the application on the board.

### 4.7 Create and run MobileNetV3

Open the repository root in VS Code. Under **ZTA Control → Model**, select
**mobilenetv3**. For the FPGA, enable **Copy to TFTP** and select the root
folder served by the host at `10.10.10.10`. For PC Sim, leave it unchecked.
Click **Generate**. The [converter](../SW/models/tools/cnn/mobilenetv3.py)
downloads the pinned ONNX model and calibration inputs on first use and
writes `SW/models/mobilenetv3/generated/MOBILENETV3.ZUF`. Both targets use
this file, including its labels.

The equivalent commands from the repository root are below. Replace the
example server directory with your own. Skip the last command for PC Sim.

```sh
make -C SW/models build MODEL=mobilenetv3
python3 tools/zuf/zuf.py SW/models/mobilenetv3/generated/MOBILENETV3.ZUF --expect MobileNetV3 classification --list
make -C SW/models tftp MODEL=mobilenetv3 TFTP_DIR="/media/sf_VM/work"
```

**Run the main demo.** Choose **Bare metal** and use `SW/src/main.cpp`.
From Multitask, press and release a user button to reach YOLOv10n, then
press and release again for MobileNetV3. The classifier has its own
full-screen view. Multitask keeps YOLOv10n in its detection tile. On PC,
`F1` advances the view and `F2` changes the image.

To start directly on the classifier, choose the commands for your target.
This path needs only the classifier model.

```sh
# PC Sim
ZTA_MOBILENET_FIRST=1 make run TARGET=pc-sim MODE=bare-metal

# FPGA
make rebuild TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS="-DZTA_MOBILENET_FIRST"
make run TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS="-DZTA_MOBILENET_FIRST"
```

**Check the load.** The [TFTP_ONLY marker](../SW/models/mobilenetv3/TFTP_ONLY)
keeps this model out of the embedded filesystem. On entering the view the
board probes the ZUF header, then requests the full file into DDR. Two
requests are normal. Look for `Loading model file MOBILENETV3.ZUF` on the
115200 baud UART. The first completed frame prints `MobileNetV3 top 1`
with its class ID, label and elapsed milliseconds. The display shows five
labels and the latest completed time. Re-enter the view to load a replacement
file. If generation is missing from the panel, check `make -C SW/models list-models`
in the same checkout and reopen the Model tab.

**Check results and timing.** Choose the test that matches the question.

| Command or option | What it measures |
| --- | --- |
| `make -C SW/models/mobilenetv3 check` | Host classification checks and the board TFTP client against a simulated server. |
| `make verify TEST_KERNEL=cnn` | Standalone kernel fixtures including the REMAP transitions. No model file or TFTP server is required. |
| `make -C SW/models/mobilenetv3 replay` | Verilator compares a planar image and an interleaved camera frame against PC results. Test-only input files are linked into the replay ELF because the simulated HAL has no Ethernet. |
| `-DZTA_CNN_PROFILE` | Append to both FPGA flag strings above. The demo reports the second frame over UART. Press `p` for another sample. Rebuild without profiling for normal operation. |

`cnn_replay_cycles` covers packing through top-five decode. `cnn_camera_cycles`
also includes the crop, channel split and resize. Convert either count to
milliseconds using `cycles × 1000 / main_clock_c`. At 100 MHz, 100,000 cycles
take one millisecond. In the [four-core HW-sim replay](../SW/apps/cnn/OPTIMIZATION.md#four-core-replay-at-100-mhz),
the two timers read 36.880 ms and 40.091 ms respectively. Both inputs
selected class 282, tiger cat. Live display timing includes camera service while the
graph runs. TFTP and the UART report are outside the interval. See the
[model walkthrough](../SW/models/mobilenetv3/README.md) for per-layer
profiling and [the kernel notes](../SW/apps/cnn/OPTIMIZATION.md) for earlier
measurements at 125 MHz.
