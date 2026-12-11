[&#8592; Home](index.md)

# ztachip Vision-AI Stack Programmer Guide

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
- [4. AI STACK](#4-ai-stack)
  - [4.1 TfliteNn](#41-tflitenn)
    - [4.1.1 ZtaStatus Create(const char *fname,TENSOR *_input, int numOutput,...)](#411-ztastatus-createconst-char-fnametensor-_input-int-numoutput)
    - [4.1.2 ZtaStatus Load(const char *fname,TENSOR *_input, int numOutput,...)](#412-ztastatus-loadconst-char-fnametensor-_input-int-numoutput)
    - [4.1.3 ZtaStatus Unload()](#413-ztastatus-unload)

</details>

## 1. INTRODUCTION

ztachip provides many pre-built acceleration functions for vision and AI applications.

To support these acceleration functions, a graph-based framework is introduced. Different vision and AI functions are connected into a graph of execution nodes.

Users can use this graph framework to integrate their own custom acceleration functions with ztachip vision-ai stack.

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

[GraphNodeVisionEncoder](../SW/apps/llm/vision_encoder.h) runs the SmolVLM vision transformer and projector. It splits the image into patches of 16 × 16 pixels and combines each 4 × 4 group of processed patches into one 576-value vector. These vectors are the image tokens consumed by [GraphNodeLLM](#38-graphnodellm).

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
encoder.Open("VISION_ZTA_Z.ZUF");
vision.Add(&encoder);
vision.Verify();
```

The caller owns both tensors. `Verify()` allocates the output buffer if needed. Read it only after the graph completes successfully. `encoder.Clear()` rewinds execution and keeps the workspace. `encoder.Reset()` frees the workspace and preserves the output and model weights. `encoder.Close()` also unloads the weights.

### 3.8 GraphNodeLLM

[GraphNodeLLM](../SW/apps/llm/llm.h) loads the language model and tokenizer, processes prompts and generates a reply one token at a time. It can answer text questions alone or use the image tokens from the encoder.

```cpp
GraphNodeLLM llm;
Graph chat;
llm.Create();
llm.Open("TEXT_ZTA.ZUF");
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

## 4. AI STACK

ztachip provides acceleration functions for the execution of Google's TensorFlowLite model.

AI stack is implemented as graph node.

The following Neural Network Layers are supported

- Convolution
- ConvolutionDepthWise
- FCN
- Add
- Concatenation
- Logistics
- ObjectDetection
- PoolAverage
- Reshape
- Relu

### 4.1 TfliteNn

This is a graph node that would execute a TensorFlowLite model.

It executes an AI model using the original TensorFlowLite trained model binary that we can be downloaded from Google website. No model retraining is required.

#### 4.1.1 ZtaStatus Create(const char *fname,TENSOR *_input, int numOutput,...)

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

#### 4.1.2 ZtaStatus Load(const char *fname,TENSOR *_input, int numOutput,...)

Same as 2.7.1

#### 4.1.3 ZtaStatus Unload()

Unload and close the current TensorFlowLite model.
