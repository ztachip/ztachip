# Camera VLM / text LLM demo for the ztachip MicroPython runtime.
# The two checkpoints actually used below are VISION_ZTA_Z.ZUF and TEXT_ZTA.ZUF;
# make them available through the configured model-file loading mechanism
# (for example, the board's TFTP download directory).
#
# There are three independently scheduled graphs:
#   graph:    camera -> color/layout copy -> display
#   graphVLM: camera -> centered planar INT8 image -> vision token tensor t2
#   graphLLM: text prompt + optional t2 -> streamed response
#
# Enter a question for text-only chat. Enter $IMAGE to encode the camera image,
# then ask questions about that image. Later questions reuse cached vision KV; live camera
# updates alone do not refresh the saved image embeddings. Press the board
# button to leave the loop and release registered zta objects.
#
# Reset releases a node's working memory while retaining its model weights.
# Resetting n4 preserves the separate output tensor t2. Before $IMAGE, n2.Reset()
# frees decoder working memory for the encoder. After encoding, queue SystemPrompt
# and VisionPrompt once. The next UserPrompt queues behind them; RunWithTimeout
# processes the requests in order. No LLM work runs to completion in this script.
# The first UserPrompt processes the image. On every completed answer, n2.Clear()
# retains the system/image KV prefix and drops just the question/answer context.

import zta

FONTSZ=16

LINE_MAX_LEN=40-1

lines=["","Enter $IMAGE to capture image","ztachip chatbot"]

blinkOn=False

userPrompt=""

llmBusy=False

vlmBusy=False

# t2 holds a completed image encoding tokens, ready to pass vision tokens to LLM
imageReady=False

SYSTEM_PROMPT = (
"You are a helpful assistant"
)

VISION_PROMPT = (
"Describe the picture"
)

def ui(_s):
    global lines
    if(_s == "\n") :
        lines[2]=lines[1]
        lines[1]=lines[0]
        lines[0]=""
    elif(_s == "\b") :
        lineLen = len(lines[0])
        if(lineLen > 0) :
            lines[0] = lines[0][0:lineLen-1]
    else :
        lines[0] = lines[0] + _s;
        lineLen = len(lines[0])
        if(lineLen > LINE_MAX_LEN) :
            lines[2]=lines[1]
            lines[1]=lines[0][0:LINE_MAX_LEN]
            lines[0]=lines[0][LINE_MAX_LEN:lineLen]
t1=zta.Tensor()
t2=zta.Tensor()

zta.CanvasDrawText("Downloading model file...",0,0)
zta.DisplayFlushCanvas()

zta.ConsoleCapture(True);
tensorInput = zta.TensorCamera()
tensorOutput = zta.TensorDisplay()
n1=zta.GraphNodeCopyAndTransform(tensorInput,tensorOutput,zta.COLOR,zta.INTERLEAVED,zta.UINT8)
graph=zta.Graph(n1)

n3=zta.GraphNodeCopyAndTransform(tensorInput,t1,zta.COLOR,zta.PLANAR,zta.INT8,
                                 64,-16,512,512,0,0,512,512)
n4=zta.GraphNodeVisionEncoder("VISION_ZTA_Z.ZUF",t1,t2)
graphVLM=zta.Graph(n3,n4)

#n2=zta.GraphNodeLLM("TEXT_ZTA.ZUF",SYSTEM_PROMPT,0.6,0.9,0.05,40,40)
n2=zta.GraphNodeLLM("TEXT_ZTA.ZUF",SYSTEM_PROMPT,0.0,0.0,0.0,0,80)

graphLLM=zta.Graph(n2)
# The constructor has queued SystemPrompt. Wait for a question, then process
# system/image/question together in timeout slices through graphLLM.


while (zta.ButtonState()==0):
    if(zta.CameraCapture()) :
        graph.Run()
        zta.CanvasDrawText(lines[2],0,0)
        zta.CanvasDrawText(lines[1],16,0)
        zta.CanvasDrawText(lines[0],32,0)
        if(llmBusy==False and vlmBusy==False) :
            if(blinkOn==True) :
                blinkOn=False
                zta.CanvasDrawText("_",32,FONTSZ*len(lines[0]))
            else :
                blinkOn=True
                zta.CanvasDrawText(" ",32,FONTSZ*len(lines[0]))
        zta.DisplayFlushCanvas()
    ch = zta.ConsoleRead()
    if(ch != 0) :
        if(llmBusy == True or vlmBusy == True) :
            # Any user input while LLM or VLM is busy is intepreted as an abort request
            # Abort both VLM and LLM if they are in progress
            ui("\n")
            ch = 0
            if(vlmBusy):
                graphVLM.Abort()
                n4.Reset()
                vlmBusy = False
                n2.SystemPrompt(SYSTEM_PROMPT) # Queue again after $LOAD's Reset.
            else:
                graphLLM.Abort()
                n2.Clear()
                llmBusy = False
            userPrompt = ""
        if(ch == 13) :
            if userPrompt=="$IMAGE" :
                ui("\n")
                ui("PROCESSING IMAGE. PLEASE WAIT...")
                ui("\n")
                # Not enough memory for both VLM and LLM. So reset LLM to free up some memory for VLM
                n2.Reset()
                imageReady = False
                llmBusy = False
                userPrompt = ""
                graphVLM.RunWithTimeout(1)
                vlmBusy = True
            else :
                ui("\n")
                n2.UserPrompt(userPrompt)
                userPrompt = ""
                llmBusy = True
                graphLLM.RunWithTimeout(10)
        elif(ch==8) :
            if(len(userPrompt)>0) :
                ui("\b")
                userPrompt = userPrompt[0:len(userPrompt)-1]
        elif(ch != 0):
            ui(chr(ch))
            userPrompt = userPrompt+chr(ch)
    if(vlmBusy) :
        if graphVLM.IsBusy() :
            graphVLM.RunWithTimeout(40)
        else :
            #VLM is completed, so pass the vision tokens to LLM as prefill.
            n4.Reset()
            vlmBusy = False
            #LLM is reset because we dont have enough memory for both VLM and LLM
            #Therefore has to rebuild LLM from scratch starting with system prompt
            n2.SystemPrompt(SYSTEM_PROMPT)
            imageReady = True
            n2.VisionPrompt(t2)
            n2.UserPrompt(VISION_PROMPT)
            llmBusy = True
            graphLLM.RunWithTimeout(10)
            #ui("\n")
            #ui("Ask something about the image")
            #ui("\n")
    if(llmBusy) :
        if(graphLLM.IsBusy()) :
            graphLLM.RunWithTimeout(40)
        s=n2.Response()
        if(len(s) > 0) :
            #Got some answer back from LLM...
            ui(s)
        if(not graphLLM.IsBusy()):
            # Clear context but keep the image.
            # Keep it as single answer/question chat for speed.
            n2.Clear()
            llmBusy = False
            ui("\n")
zta.ConsoleCapture(False)
zta.DeleteAll()

