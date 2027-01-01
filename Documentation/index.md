# ztachip Documentation

A multicore, data-aware, embedded RISC-V accelerator for edge vision and AI inference.
Fully open source — hardware and software — under the Apache 2.0 license.

### [Getting Started with ZTACHIP](GettingStarted.md)

Install or update ZTACHIP, then run the camera and chatbot tutorials in VS Code on an FPGA or in PC Sim.

### [Technical Overview](Overview.md)

What ztachip is, the problem it solves and what it achieves. Explains why a
domain-specific architecture is needed for edge AI, what the project provides,
and how it compares on performance and power.

### [Hardware Architecture](HardwareDesign.md)

How the hardware is put together, component by component: the tensor processor
that coordinates everything, the engines that move tensor data to and from
memory, the floating point unit, and the array of VLIW cores that do the
arithmetic. Each component links to its RTL source.

### [Programmer's Guide](ztachip_programmer_guide.md)

How to program ztachip directly, in its own tensor language. Covers describing
data as tensors, moving them between memories, and running operators on them,
plus the PCORE programs that define those operators. See the worked example of
[four FPU activation maps in one batch](ztachip_programmer_guide.md#2541-four-maps-in-one-batch).

### [VisionAI Stack Programmer's Guide](visionai_programmer_guide.md)

Prepare MobileNetV3-Small, YOLOv10n and SmolVLM2 model files. Connect image processing, classification, detection, vision encoder and language model nodes in a C++ graph. Start with the [classifier camera demo](visionai_programmer_guide.md#47-create-and-run-mobilenetv3).

### [MicroPython Programmer's Guide](../micropython/MicropythonUserGuide.md)

Build the same graphs in MicroPython. Capture a frame, draw detections and ask the chatbot about the image.

### [Command-line guide for AI agents](AI-Agents.md)

Develop and debug kernels autonomously in the cloud with the same Make and GDB tools that power the ZTACHIP extension for VS Code.
