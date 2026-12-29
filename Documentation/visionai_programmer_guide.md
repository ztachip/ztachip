[&#8592; Home](index.md)

# ztachip Vision-AI Programmer’s Guide

[Create a YOLOv10n model](#42-create-a-yolov10n-model) · [Create SmolVLM2 models](#43-create-smolvlm2-models) · [Upgrade older files](#44-upgrade-existing-models) · [Install and verify](#45-install-and-verify-models)

<details>
<summary><b>Contents</b></summary>

- [1. INTRODUCTION](#1-introduction)
- [2. GRAPH FRAMEWORK](#2-graph-framework)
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
- [3. VISION STACK](#3-vision-stack)
  - [3.1 GraphNodeCanny](#31-graphnodecanny)
    - [3.1.1 GraphNodeCanny(TENSOR *input,TENSOR *output)](#311-graphnodecannytensor-inputtensor-output)
    - [3.1.2 Create(TENSOR *input,TENSOR *output)](#312-createtensor-inputtensor-output)
    - [3.1.3 void SetThreshold(int _loThreshold,int _hiThreshold)](#313-void-setthresholdint-_lothresholdint-_hithreshold)
    - [3.1.4 void GetThreshold(int *_loThreshold,int *_hiThreshold)](#314-void-getthresholdint-_lothresholdint-_hithreshold)
  - [3.2 GraphNodeColorAndReshape](#32-graphnodecolorandreshape)
    - [3.2.1 GraphNodeColorAndReshape( TENSOR *input, TENSOR *output, TensorObjType _dstColorSpace, TensorFormat _dstFormat, int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0, int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0)](#321-graphnodecolorandreshape-tensor-input-tensor-output-tensorobjtype-_dstcolorspace-tensorformat-_dstformat-int-clip_x0-int-clip_y0-int-clip_w0-int-clip_h0-int-dst_x0-int-dst_y0-int-dst_w0-int-dst_h0)
    - [3.2.2 Create( TENSOR *input, TENSOR *output, TensorObjType _dstColorSpace, TensorFormat _dstFormat, int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0, int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0)](#322-create-tensor-input-tensor-output-tensorobjtype-_dstcolorspace-tensorformat-_dstformat-int-clip_x0-int-clip_y0-int-clip_w0-int-clip_h0-int-dst_x0-int-dst_y0-int-dst_w0-int-dst_h0)
  - [3.3 GraphNodeGaussian](#33-graphnodegaussian)
    - [3.3.1 GraphNodeGaussian(TENSOR *input,TENSOR *output)](#331-graphnodegaussiantensor-inputtensor-output)
    - [3.3.2 ZtaStatus Create(TENSOR *input,TENSOR *output)](#332-ztastatus-createtensor-inputtensor-output)
    - [3.3.3 void SetSigma(float _sigma)](#333-void-setsigmafloat-_sigma)
    - [3.3.4 float GetSigma()](#334-float-getsigma)
  - [3.4 GraphNodeHarris](#34-graphnodeharris)
    - [3.4.1 GraphNodeHarris(TENSOR *input,TENSOR *output)](#341-graphnodeharristensor-inputtensor-output)
    - [3.4.2 ZtaStatus Create(TENSOR *input,TENSOR *output)](#342-ztastatus-createtensor-inputtensor-output)
  - [3.5 GraphNodeOpticalFlow](#35-graphnodeopticalflow)
    - [3.5.1 GraphNodeOpticalFlow(TENSOR *input1, TENSOR *x_gradient, TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect, TENSOR *y_vect, TENSOR *display)](#351-graphnodeopticalflowtensor-input1-tensor-x_gradient-tensor-y_gradient-tensor-t_gradient-tensor-x_vect-tensor-y_vect-tensor-display)
    - [3.5.2 ZtaStatus Create(TENSOR *input1, TENSOR *x_gradient, TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect, TENSOR *y_vect, TENSOR *display)](#352-ztastatus-createtensor-input1-tensor-x_gradient-tensor-y_gradient-tensor-t_gradient-tensor-x_vect-tensor-y_vect-tensor-display)
  - [3.6 GraphNodeResize](#36-graphnoderesize)
    - [3.6.1 GraphNodeResize(TENSOR *input,TENSOR *output,int w,int h)](#361-graphnoderesizetensor-inputtensor-outputint-wint-h)
    - [3.6.2 ZtaStatus Create(TENSOR *input,TENSOR *output,int w,int h)](#362-ztastatus-createtensor-inputtensor-outputint-wint-h)
  - [3.7 GraphNodeVisionEncoder](#37-graphnodevisionencoder)
  - [3.8 GraphNodeLLM](#38-graphnodellm)
    - [3.8.1 Asking about a frame](#381-asking-about-a-frame)
  - [3.9 Graph::Abort()](#39-graphabort)
- [4. AI models and deployment](#4-ai-models-and-deployment)
  - [4.1 Choose the model files](#41-choose-the-model-files)
  - [4.2 Create a YOLOv10n model](#42-create-a-yolov10n-model)
  - [4.3 Create SmolVLM2 models](#43-create-smolvlm2-models)
  - [4.4 Upgrade existing models](#44-upgrade-existing-models)
  - [4.5 Install and verify models](#45-install-and-verify-models)
  - [4.6 Run YOLOv10n from C++](#46-run-yolov10n-from-c)
  - [4.7 Add a model family](#47-add-a-model-family)
  - [4.8 TfliteNn](#48-tflitenn)

</details>

## 1. INTRODUCTION

Build a graph from camera, image processing and inference nodes. A tensor carries each result to the next node. The same graph can run against reference kernels in the PC simulator and accelerated kernels on the board.

If you already have model files, start with [installation and verification](#45-install-and-verify-models). If you use MicroPython, follow the same model instructions here, then use the [Python API examples](../micropython/MicropythonUserGuide.md#128-graphnodeobjectdetectioninput).

## 2. GRAPH FRAMEWORK

Graph is a ztachip framework used to connect different processing nodes together. It is a particularly popular framework used by many other AI and vision frameworks such as OpenCV, TensorFLow, OpenVX, etc.

Each ztachip acceleration functions are packaged as a graph node.

The flow of execution is then specified by how the graph nodes are connected to form a graph.

There can be multiple Graph objects representing different execution flow.

ztachip graph framework is composed of the following C++ classes:

- TENSOR: Objects that encapsulate tensor data objects. They are used as...
  - Input tensor data to a graph
  - Output result tensor data from a graph.
  - Intermediate tensor to transfer data between graph nodes.
- GraphNode
  - Unit of execution in a graph. GraphNode takes input data tensor from previous graph nodes and transfer output data tensor to next graph nodes.
- Graph
  - Objects that represent the graph.

### 2.1 Graph structure

Diagram below illustrates how the main objects of a Graph are interconnected.

![Main objects of a Graph](assets/visionai-graph-objects.svg)

### 2.2 TENSOR

TENSOR class encapsulates tensor data objects.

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

Clear or reset the interrupted node before calling `Prepare()` again. See [cancelling a reply or image encoding](#39-graphabort).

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
      graph[0].Run(10);
   if(graph[1].IsRunning())
      graph[1].Run(10);
}
// Done. Result are now in tensor_output[0] and tensor_output[1]
```

## 3. VISION STACK

The [graph framework](#24-graph) connects nodes for edge detection, color conversion, reshaping, filtering, feature detection, optical flow and resizing.

The [camera chatbot](../SW/src/vision_ai.cpp) runs image encoding and text generation in separate graphs so they can reuse the same working memory.

- [GraphNodeVisionEncoder](#37-graphnodevisionencoder) converts one camera frame into image embeddings.
- [GraphNodeLLM](#38-graphnodellm) generates text from a question and optional image embeddings.
- [Graph::Abort()](#39-graphabort) stops the active graph when the user cancels.

### 3.1 GraphNodeCanny

GraphNodeCanny is graph node implementing edge detection algorithm based on canny edge detector algorithm.

#### 3.1.1 GraphNodeCanny(TENSOR *input,TENSOR *output)

Constructor for this graph node.

Input

| Name | Description |
| --- | --- |
| input | Input image to perform edge detection |
| output | Output tensor will be initialized to have the same width and height as input tensor but with the following tensor attributes<br>• DataType = TensorDataTypeUint8<br>• DataFormat = TensorFormatSplit<br>• ObjType = TensorObjTypeMonochromeSingleChannel |

#### 3.1.2 Create(TENSOR *input,TENSOR *output)

Call to initialize graph node when default constructor was used.

Parameters are like 2.1.1

#### 3.1.3 void SetThreshold(int _loThreshold,int _hiThreshold)

Setting edge detection threshold

Input

| Name | Description |
| --- | --- |
| _loThreshold | Reject gradients below this threshold. The default is 81 and the maximum is 255. |
| _hiThreshold | Accept gradients above this threshold. The default is 163 and the maximum is 255. |

Output:

None

#### 3.1.4 void GetThreshold(int *_loThreshold,int *_hiThreshold)

Return current edge detection threshold

### 3.2 GraphNodeColorAndReshape

This graph node performs color space conversion and tensor reshaping.

#### 3.2.1 GraphNodeColorAndReshape( TENSOR *input, TENSOR *output, TensorObjType _dstColorSpace, TensorFormat _dstFormat, int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0, int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0)

Constructor for this graph node.

Transform and copy input tensor to output tensor.

Transform from a source tensor with a DataType/DataFormat to a destination tensor with a different DataType/DataFormat.

Input

<table>
<tr><th>Name</th><th>Description</th></tr>
<tr><td>input</td><td>Input tensor</td></tr>
<tr><td>output</td><td>Output tensor</td></tr>
<tr><td>_dstColorSpace</td><td>Object type of destination tensor</td></tr>
<tr><td>_dstFormat</td><td>Data format layout of destination tensor</td></tr>
<tr><td>clip_x</td><td rowspan="4">Source rectangle with origin (clip_x, clip_y) and size clip_w × clip_h.</td></tr>
<tr><td>clip_y</td></tr>
<tr><td>clip_w</td></tr>
<tr><td>clip_h</td></tr>
<tr><td>dst_x</td><td rowspan="4">Destination rectangle with origin (dst_x, dst_y) and size dst_w × dst_h.</td></tr>
<tr><td>dst_y</td></tr>
<tr><td>dst_w</td></tr>
<tr><td>dst_h</td></tr>
</table>

#### 3.2.2 Create( TENSOR *input, TENSOR *output, TensorObjType _dstColorSpace, TensorFormat _dstFormat, int clip_x=0, int clip_y=0, int clip_w=0, int clip_h=0, int dst_x=0, int dst_y=0, int dst_w=0, int dst_h=0)

Call to initialize graph node when default constructor was used.

Parameters are like 2.2.1

### 3.3 GraphNodeGaussian

This graph node performs image blurring using a Gaussian filter.

#### 3.3.1 GraphNodeGaussian(TENSOR *input,TENSOR *output)

Constructor for this graph node.

Input:

| Name | Description |
| --- | --- |
| input | Input tensor to apply the gaussian filter. |
| output | Output tensor. |

#### 3.3.2 ZtaStatus Create(TENSOR *input,TENSOR *output)

Call to initialize graph node when default constructor was used.

Parameters are like 2.3.1

#### 3.3.3 void SetSigma(float _sigma)

Set sigma value of the gaussian filter.

#### 3.3.4 float GetSigma()

Return current sigma value of the the gaussian filter.

### 3.4 GraphNodeHarris

This graph node performs Harris-Corner feature detection on an image.

#### 3.4.1 GraphNodeHarris(TENSOR *input,TENSOR *output)

Constructor for this graph node.

Input:

| Name | Description |
| --- | --- |
| input | Input tensor. |
| output | INT16 feature scores with the input width and height. Zero means no detection. |

#### 3.4.2 ZtaStatus Create(TENSOR *input,TENSOR *output)

Call to initialize graph node when default constructor was used.

Parameters are like 2.4.1

### 3.5 GraphNodeOpticalFlow

This graph node performs optical flow algorithm for motion detection on two images captured consecutively in time.

#### 3.5.1 GraphNodeOpticalFlow(TENSOR *input1, TENSOR *x_gradient, TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect, TENSOR *y_vect, TENSOR *display)

Constructor for this graph node.

Input

| Name | Description |
| --- | --- |
| input1 | Alias a new image buffer on each run. Keep the previous buffer valid and unchanged for motion detection. |
| x_gradient | Height × width INT16 buffer for the horizontal gradient. |
| y_gradient | Height × width INT16 buffer for the vertical gradient. |
| t_gradient | Height × width INT16 buffer for the temporal gradient. |
| x_vect | x component of motion vector |
| y_vect | y component of motion vector |
| display | Optional 3 × height × width buffer. Pass 0 to disable the display. Red indicates rightward movement, green leftward and blue vertical. Intensity indicates magnitude. |

#### 3.5.2 ZtaStatus Create(TENSOR *input1, TENSOR *x_gradient, TENSOR *y_gradient, TENSOR *t_gradient, TENSOR *x_vect, TENSOR *y_vect, TENSOR *display)

Call to initialize graph node when default constructor was used.

Parameters are like 2.5.1

### 3.6 GraphNodeResize

This graph node performs image resize

#### 3.6.1 GraphNodeResize(TENSOR *input,TENSOR *output,int w,int h)

Resize image

| Name | Description |
| --- | --- |
| input | Input tensor to be resized |
| output | Output tensor |
| w | Width of image after resizing |
| h | Height of image after resizing |

#### 3.6.2 ZtaStatus Create(TENSOR *input,TENSOR *output,int w,int h)

Call to initialize graph node when default constructor was used.

Parameters are like 2.6.1

### 3.7 GraphNodeVisionEncoder

[Create the SmolVLM2 vision file](#43-create-smolvlm2-models) before calling `Open`.

[GraphNodeVisionEncoder](../SW/apps/llm/vision_encoder.h) runs the SmolVLM2 vision transformer and projector. It splits the image into patches of 16 × 16 pixels and combines each 4 × 4 group of processed patches into one 576-value vector. These vectors are the image tokens consumed by [GraphNodeLLM](#38-graphnodellm).

| Planar RGB input (INT8) | Image tokens (FP32) |
| --- | --- |
| `[3, 512, 512]` (default) | `[64, 576]` |
| `[3, 256, 256]` | `[16, 576]` |

Provide a `TensorFormatSplit` RGB tensor with each channel value set to `max(-127, pixel - 128)`. The demo uses [GraphNodeColorAndReshape](#32-graphnodecolorandreshape) before the encoder. Choose the image dimensions in `Create()` before loading the weights.

```cpp
// image already contains a preprocessed 512 x 512 frame.
TENSOR tokens;
GraphNodeVisionEncoder encoder;
Graph vision;
encoder.Create(&image, &tokens, 512, 512);
if (encoder.Open("VISION_ZTA_Z.ZUF") != ZtaStatusOk) return ZtaStatusFail;
vision.Add(&encoder);
vision.Verify();
```

The caller owns both tensors. `Verify()` allocates the output buffer if needed. Read it only after the graph completes successfully. `encoder.Clear()` rewinds execution and keeps the workspace. `encoder.Reset()` frees the workspace and preserves the output and model weights. `encoder.Close()` also unloads the weights.

### 3.8 GraphNodeLLM

[Create the SmolVLM2 text file](#43-create-smolvlm2-models) for the selected platform.

[GraphNodeLLM](../SW/apps/llm/llm.h) loads the language model and tokenizer, processes prompts and generates a reply one token at a time. It can answer text questions alone or use the image tokens from the encoder.

```cpp
GraphNodeLLM llm;
Graph chat;
llm.Create();
if (llm.Open("TEXT_ZTA.ZUF") != ZtaStatusOk) return ZtaStatusFail;
llm.SetSamplingPolicyGreedy(40);
chat.Add(&llm);
chat.Verify();
```

#### 3.8.1 Asking about a frame

For each new frame, release the decoder workspace before running the encoder. This example assumes each status check succeeds. For text-only chat, start at `SystemPrompt()` and omit `VisionPrompt()`.

```cpp
const char* systemPrompt = "You are a helpful assistant";
llm.Reset();
vision.Prepare();
vision.RunUntilCompletion();
encoder.Reset();

llm.SystemPrompt(systemPrompt);
llm.VisionPrompt(&tokens);
llm.UserPrompt("What do you see?");
chat.Prepare();
chat.RunUntilCompletion();
std::string answer = llm.m_output;
llm.Clear();
```

Submit the prompts in order without running the graph between them. `SystemPrompt()` supplies initial instructions. `VisionPrompt()` borrows the tensor. When activated, it replaces the previous image and dialogue while preserving the system prompt. Keep the tensor unchanged through the first reply. Only `UserPrompt()` requests an answer.

The first question processes the image tokens. After `llm.Clear()`, repeat the steps from `UserPrompt()` onward to ask another independent question about the same frame. The decoder reuses the cached image tokens.

| Method | What it keeps |
| --- | --- |
| `llm.Clear()` | Keeps working memory and the completed system and image entries in the key/value (KV) cache. Discards dialogue, queued prompts, staged input and unread output. |
| `llm.Reset()` | Keeps weights and tokenizer. Frees working memory and clears all context. Submit `SystemPrompt()` again before resuming. |
| `llm.Close()` | Releases the model, tokenizer and working memory. |

### 3.9 Graph::Abort()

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
llm.SystemPrompt(systemPrompt);
```

Discard incomplete image output. Call `Prepare()` before the next run. The graph still contains its nodes.

<a id="4-ai-stack"></a>

## 4. AI models and deployment

### 4.1 Choose the model files

The stock detector already includes the 320 × 320 YOLOv10n model. To use it, skip to [Install and verify](#45-install-and-verify-models). Build other models once on the host. The same files work in C++ and MicroPython. Run the commands from the repository root (`cd ~/ztachip` in the Ubuntu VM) with Python 3.12. If you already have older weights, see [Upgrade existing models](#44-upgrade-existing-models).

| Task | Build instructions | PC simulator | Gen1 FPGA |
| --- | --- | --- | --- |
| Object detection | [YOLOv10n](#42-create-a-yolov10n-model) | `SW/fs/Y10N.ZUF` | `Y10N.ZUF` embedded in the ELF |
| Text generation | [SmolVLM2 text](#43-create-smolvlm2-models) | `TEXT_SIM_PC.ZUF` | `TEXT_ZTA.ZUF` |
| Image encoding | [SmolVLM2 vision](#43-create-smolvlm2-models) | `VISION_SIM_PC.ZUF` | `VISION_ZTA_Z.ZUF` |
| Existing TensorFlow Lite classification | [TfliteNn](#48-tflitenn) | Original `.tflite` file | Original `.tflite` file |

The visual chatbot uses both SmolVLM2 files for its platform. Text-only inference uses the text file. Object detection needs only the YOLO file. TensorFlow Lite models load directly without a ZUF conversion.

### 4.2 Create a YOLOv10n model

**Prepare the converter and weights.** The [converter](../SW/apps/yolo/models/convert.py) checks the exact ONNX export below. Use the pinned revision so the graph and detection heads match.

```sh
python3.12 -m venv .venv-yolo
.venv-yolo/bin/python -m pip install -r SW/apps/yolo/models/requirements.txt
REV=57657320425ee34056408a57ad9d29c4d4815bd8
curl -fL "https://huggingface.co/onnx-community/yolov10n/resolve/$REV/onnx/model.onnx" -o y10n.onnx
```

**Choose calibration images.** Place representative PNG, JPEG or BMP images in `calibration/`. The converter uses the first 64 images in sorted path order, or all images if fewer are available. To reproduce the sample setup instead, download COCO128 and use `coco128/images/train2017` as the image directory.

```sh
curl -fL https://github.com/ultralytics/assets/releases/download/v0.0.0/coco128.zip -o coco128.zip
unzip -q coco128.zip
```

**Build and check the model.** The example uses COCO128. Set `IMAGES=calibration` for your own images. Start with `SIZE=320` on Gen1. Change it to `256` or `640` and rerun this block to build another size.

```sh
IMAGES=coco128/images/train2017
SIZE=320
OUT="models/$SIZE/Y10N.ZUF"
mkdir -p "models/$SIZE"
.venv-yolo/bin/python SW/apps/yolo/models/convert.py y10n.onnx "$IMAGES" --size "$SIZE" --count 64 -o "$OUT"
.venv-yolo/bin/python SW/apps/yolo/models/check_quant.py "$OUT"
python3 tools/zuf/zuf.py "$OUT" --expect YOLOv10 detection
```

Use `models/320/Y10N.ZUF` for either PC or FPGA at 320 × 320. Each file holds one resolution. Follow [the installation steps](#45-install-and-verify-models) to switch models. The three sizes use the same nano architecture. See the [YOLO model tools](../SW/apps/yolo/models/README.md) for evaluation on separate images.

### 4.3 Create SmolVLM2 models

**Prepare the generator.** The [SmolVLM2 generator](../SW/apps/llm/models/generate_zuf.py) downloads the pinned `HuggingFaceTB/SmolVLM2-256M-Video-Instruct` checkpoint on first use. For a local copy, add `--checkpoint /path/to/checkpoint` to the generation command. The directory must contain the checkpoint’s safetensors and JSON files.

```sh
python3.12 -m venv .venv-smol
.venv-smol/bin/python -m pip install -r SW/apps/llm/models/requirements.txt
```

Run the block for your platform. **Each command builds both components** from one checkpoint. The text file includes the tokenizer. The vision file includes the projector. Use a fresh output directory for each build.

**Gen1 FPGA** uses weights packed for PCORE.

```sh
.venv-smol/bin/python SW/apps/llm/models/generate_zuf.py --target zta --out-dir models/board --verify-known
python3 tools/zuf/zuf.py models/board/TEXT_ZTA.ZUF --expect SmolVLM2 text
python3 tools/zuf/zuf.py models/board/VISION_ZTA_Z.ZUF --expect SmolVLM2 vision
```

**PC simulation** uses row-major weights. Generate the PC pair separately even if you already have the FPGA files.

```sh
.venv-smol/bin/python SW/apps/llm/models/generate_zuf.py --target sim_pc --out-dir models/pc --verify-known
python3 tools/zuf/zuf.py models/pc/TEXT_SIM_PC.ZUF --expect SmolVLM2 text
python3 tools/zuf/zuf.py models/pc/VISION_SIM_PC.ZUF --expect SmolVLM2 vision
```

The commands use the default INT8 token embeddings and disable FP16 subnormals. `--verify-known` checks the exported records against the saved hashes for that target. Look for `"requested_comparisons_passed": true` in `build_report.json` in the output directory. Keep this report on the host. See the [SmolVLM2 options](../SW/apps/llm/models/README.md) for other configurations.

### 4.4 Upgrade existing models

Keep a copy of the original ELF and weights together. The following commands take the released packed `Y10N.ZTA` version 3 and the earlier layout-marked SmolVLM2-256M files from `old/`. Run the commands for the models you own. These migration tools use the Python standard library and write new files.

```sh
mkdir -p models/upgrade
python3 SW/apps/yolo/models/yolo_format.py old/Y10N.ZTA models/upgrade/Y10N.ZUF
python3 SW/apps/llm/models/upgrade_zuf.py old/TEXT_ZTA.ZUF models/upgrade/TEXT_ZTA.ZUF
python3 SW/apps/llm/models/upgrade_zuf.py old/VISION_ZTA_Z.ZUF models/upgrade/VISION_ZTA_Z.ZUF
```

For row-major files, run `upgrade_zuf.py` once per `*_SIM_PC.ZUF` input and keep the corresponding PC names. The tool verifies each original payload. It preserves the layout. If the original schema or layout is unsupported, regenerate from the checkpoint. Never add a model label by hand.

### 4.5 Install and verify models

The [inspector](../tools/zuf/zuf.py) commands above check `model.name` and `model.component`. Add `--list` to inspect the records. The [runtime](../SW/base/zuf.cpp) checks the identity when opening a file. Each application also checks its required layout and schema. Renaming a file leaves its layout unchanged.

**YOLOv10n on FPGA.** The bare-metal and MicroPython builds embed `SW/fs/Y10N.ZUF`. The detector reads the weights in place through newlib. To open the camera demo immediately and skip the chatbot at startup, run

```sh
make rebuild TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS=-DZTA_YOLO_FIRST
make run TARGET=fpga MODE=bare-metal DEBUG=no EXTRA_CFLAGS=-DZTA_YOLO_FIRST
```

UART prints `Loading embedded model file Y10N.ZUF`. The detector works without a TFTP server. To use a different resolution, replace `SW/fs/Y10N.ZUF` with your converted file, rebuild the selected application and load the new ELF. The standalone kernel test uses its own fixtures.

**PC simulator.** The demo reads `SW/fs/Y10N.ZUF` by default. To try another resolution, set `ZTA_MODELS` to an absolute directory containing your alternate `Y10N.ZUF`. Start the detector with

```sh
ZTA_YOLO_FIRST=1 make run TARGET=pc-sim MODE=bare-metal
```

**SmolVLM2.** On FPGA, put the required text and vision files in the TFTP root at `10.10.10.10`. On PC use `ZTA_MODELS="$PWD/models/pc"`. The PC HAL translates the board’s SmolVLM2 filenames to the PC filenames.

The default bare-metal demo starts with VLM Chatbot. If a model fails to load, the display names the file. For the original `VLM_SUPPORT` release, [upgrade both files](#44-upgrade-existing-models) before serving them. Press `R` over UART or in the simulator window to retry. A board button or `F1` opens the four camera views. The upper-right heading shows `YOLOv10n -- ms` until the first pass completes. Detection boxes appear in the upper-left tile.

| Symptom | Action |
| --- | --- |
| Cannot read the header | For YOLO check `SW/fs/Y10N.ZUF` and rebuild the FPGA application. For SmolVLM2 check the PC model directory or the board’s TFTP service. |
| Missing or invalid identity | Upgrade or regenerate the old file. |
| Expected one model or component, got another | Inspect the file at that path and replace it with the right component. |
| Identity passes but the node rejects the file | Check the target layout, YOLO variant and schema. Restore a complete file if the copy was interrupted. |
| Graph verification fails | For YOLO use planar UINT8 RGB and resize to the side reported by the loaded detector. |

### 4.6 Run YOLOv10n from C++

The [camera demo](../SW/src/vision_ai.cpp) uses [GraphNodeYolo](../SW/apps/yolo/yolo.h) in both full-screen and four-panel views. Create the detector first to read its resolution. Add the resize node first in execution order. In this example `rgb` is a planar RGB UINT8 tensor populated by [GraphNodeColorAndReshape](#32-graphnodecolorandreshape). Keep the graph, nodes and tensors alive across frames.

```cpp
TENSOR input;
GraphNodeResize resize;
GraphNodeYolo detector;
Graph graph;
if (detector.Create(&input) != ZtaStatusOk) return ZtaStatusFail;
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

Read up to four COCO detections after the graph completes. Each box contains normalized `x1, y1, x2, y2` coordinates and a score. Multiply x by the display width and y by its height, then clip to valid pixels. The one-to-one head already selects detections without a separate NMS stage. For time-sliced display updates, use the scheduler in the camera demo. See [MicroPython detection](../micropython/MicropythonUserGuide.md#128-graphnodeobjectdetectioninput) for the Python tuple format.

### 4.7 Add a model family

1. Define an exact family name, component and schema. Specify shapes, quantization, byte order, alignment and which layouts the PC and board accept.
2. Put calibration and model-specific conversion under `SW/apps/<app>/models/`. Use [zuf.py](../tools/zuf/README.md) to write the shared container. Keep model-specific operators out of the file reader.
3. In the graph node call `ZUF::Open` with the expected identity. Check every required key, type, count and byte range before giving pointers to the accelerator. Keep the file open until the last job is complete.
4. Compare the PC reference with the source model on the same inputs. Test a wrong family and component. Verify accelerated kernels in Verilator, then measure the full camera graph on the target.

<a id="41-tflitenn"></a>

### 4.8 TfliteNn

Use this node for existing TensorFlow Lite graphs such as image classification. The supported operators include convolution, depthwise convolution, fully connected, add, concatenation, logistic, object detection, average pooling, reshape and ReLU. The current object detection demos use [YOLOv10n](#42-create-a-yolov10n-model).

#### 4.8.1 ZtaStatus Create(const char *fname,TENSOR *_input, int numOutput,...)

Load a TensorFlowLite model and prepare for inferencing.

Input

| Name | Description |
| --- | --- |
| fname | TensorFlow Lite model filename ending in `.tflite`. |
| _input | Input tensor to the model. |
| numOutput | Number of output tensors expected. After this parameter, we expect numOutput numbers of tensors to follow |

Output:

- ZtaStatusOk if successful
- ZtaStatusFail otherwise.

#### 4.8.2 ZtaStatus Load(const char *fname,TENSOR *_input, int numOutput,...)

Same as 2.7.1

#### 4.8.3 ZtaStatus Unload()

Unload and close the current TensorFlowLite model.
