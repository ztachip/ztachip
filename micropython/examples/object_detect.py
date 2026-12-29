# YOLOv10n camera demo. The FPGA firmware embeds SW/fs/Y10N.ZUF.
# Read the exported resolution once. Verification follows graph order, so
# create the detector first and put the resize before it in the graph.
# GetObjects returns (left, top, right, bottom, percent, label).
# Canvas calls use (row, column). Draw only after the graph has completed.

import zta

tensorInput = zta.TensorCamera()
tensorOutput = zta.TensorDisplay()
t1 = zta.Tensor()
t2 = zta.Tensor()
n1=zta.GraphNodeCopyAndTransform(tensorInput,t1,zta.COLOR,zta.PLANAR,zta.UINT8)
n3=zta.GraphNodeObjectDetection(t2)
side=n3.GetInputSize()
n2=zta.GraphNodeResize(t1,t2,side,side)
n4=zta.GraphNodeCopyAndTransform(tensorInput,tensorOutput,zta.COLOR,zta.INTERLEAVED,zta.UINT8)
graph=zta.Graph(n1,n2,n3,n4)
while (zta.ButtonState()==0):
   if(zta.CameraCapture()) :
       graph.Run()
       objects=n3.GetObjects()
       zta.CanvasDrawText('YOLOv10n {} msec'.format(zta.GetElapsedTimeMsec()),0,0)
       for object in objects:
          zta.CanvasDrawText(object[5],object[1],object[0])
          zta.CanvasDrawRectangle((object[1],object[0]),(object[3],object[2]))
       zta.DisplayFlushCanvas()
zta.DeleteAll()
