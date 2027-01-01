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

Write tensor and PCORE programs. Move data between memories, schedule
operators and apply activation maps to FPU results with REMAP.

### [VisionAI Stack Programmer's Guide](visionai_programmer_guide.md)

Build C++ graphs for image processing, classification with MobileNetV3-Small,
object detection with YOLOv10n and visual chat with SmolVLM2.

### [MicroPython Programmer's Guide](../micropython/MicropythonUserGuide.md)

Build the same graphs in MicroPython. Capture a frame, draw detections and ask the chatbot about the image.

### [Command-line guide for AI agents](AI-Agents.md)

Develop and debug kernels autonomously in the cloud with the same Make and GDB tools that power the ZTACHIP extension for VS Code.
