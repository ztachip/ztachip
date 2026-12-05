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
# Enter a question for text-only chat. Enter $LOAD to encode the camera image,
# then ask questions about that image. Later questions reuse t2; live camera
# updates alone do not refresh the saved image embeddings. Press the board
# button to leave the loop and release registered zta objects.
#
# Reset releases a node's working memory while retaining its model weights.
# Resetting n4 preserves the separate output tensor t2. Resetting n2 clears
# conversation history, so completed questions are independent. The initial
# system prompt is run once; it is not resubmitted after a Reset.
#
# Comments describe the existing behavior; executable code is unchanged.

import zta

# Display uses 16-pixel character cells. A 640-pixel row fits 40 cells;
# reserve one cell for the blinking cursor.
FONTSZ=16

LINE_MAX_LEN=40-1

# Three display rows: lines[0] is the current/bottom row; lines[2] is oldest.
# This small display history is separate from userPrompt and the LLM context.
lines=["","Enter a question","ztachip chatbot"]

# True: show the typing cursor. False: show model output/status instead.
# This is a UI flag; the graph's IsBusy() separately tracks scheduled work.
inputMode=True

blinkOn=False

# Accumulate console characters here until Enter submits the question.
userPrompt=""

# vlmBusy selects vision-graph polling; vlmAvail records whether t2 contains
# an image that may be attached to a question. A new $LOAD invalidates it until
# encoding finishes. Neither flag means that the model weights are unloaded.
vlmBusy=False

vlmAvail=False

SYSTEM_PROMPT = (
"You are a helpful assistant"
)


# Update display strings only; drawing happens on the next captured frame.
# An exact newline scrolls the three rows; an exact backspace removes one
# character. Other strings append to the current row, with one wrap at 39
# characters. Embedded newlines and multiple wraps in a long chunk are not
# parsed separately by this helper.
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

# Intermediate/output storage is allocated through graph setup/verification.
# t1: preprocessed image, planar signed INT8 [3,512,512].
# t2: FP32 vision embeddings; for this encoder's 512-pixel input, [64,576].
# Keep t2 alive while the LLM consumes it, including across n4.Reset().
t1=zta.Tensor()
t2=zta.Tensor()
# Present the status before constructing model nodes, which load checkpoints.
zta.CanvasDrawText("Downloading model file...",0,0)
zta.DisplayFlushCanvas()
# Route console input to this script until normal exit restores console use.
zta.ConsoleCapture(True);
# Camera/display tensors provide access to the board's image buffers.
# n1 copies the latest camera image to the display in interleaved UINT8 RGB.
# This fast graph runs to completion on each new frame.
tensorInput = zta.TensorCamera()
tensorOutput = zta.TensorDisplay()
n1=zta.GraphNodeCopyAndTransform(tensorInput,tensorOutput,zta.COLOR,zta.INTERLEAVED,zta.UINT8)
graph=zta.Graph(n1)
# Vision preprocessing: arguments after INT8 are
# clip_x, clip_y, clip_width, clip_height, dst_x, dst_y, dst_width, dst_height.
# The color node converts interleaved UINT8 RGB to signed planar INT8 RGB;
# the encoder expects pixel values max(-127, unsigned_pixel - 128).
# The 512-square view crops 64 pixels from each horizontal edge and pads
# 16 rows above/below the 640x480 frame; it is not a resize operation.
# Center 512x512 in the 640x480 camera frame; the color kernel pads clip_y=-16.
n3=zta.GraphNodeCopyAndTransform(tensorInput,t1,zta.COLOR,zta.PLANAR,zta.INT8,
                                 64,-16,512,512,0,0,512,512)
# n4 converts t1 into image embeddings for the text model. The graph runs
# only when requested by $LOAD; constructing it does not encode every frame.
n4=zta.GraphNodeVisionEncoder("VISION_ZTA_Z.ZUF",t1,t2)
graphVLM=zta.Graph(n3,n4)
# LLM arguments: checkpoint, initial system prompt, temperature=0.6,
# top-p=0.9, min-p=0.05, top-k=40, maximum response tokens=40.
# The constructor queues the system prompt; Run below completes its prefill.
n2=zta.GraphNodeLLM("TEXT_ZTA.ZUF",SYSTEM_PROMPT,0.6,0.9,0.05,40,40)
graphLLM=zta.Graph(n2)
graphLLM.Run() # Complete the queued system prompt after all graphs are created.

# Cooperative event loop. Graph timeouts below are millisecond execution
# slices: return to Python between slices so camera/UI/input can be serviced.
# They are not an overall deadline for image encoding or answer generation.
while (zta.ButtonState()==0):
    # Refresh the background and overlay only when a new camera frame arrives.
    # Cursor blink speed therefore follows the frame/loop rate, not a timer.
    if(zta.CameraCapture()) :
        graph.Run()
        zta.CanvasDrawText(lines[2],0,0)
        zta.CanvasDrawText(lines[1],16,0)
        zta.CanvasDrawText(lines[0],32,0)
        if(inputMode==True) :
            if(blinkOn==True) :
                blinkOn=False
                zta.CanvasDrawText("_",32,FONTSZ*len(lines[0]))
            else :
                blinkOn=True
                zta.CanvasDrawText(" ",32,FONTSZ*len(lines[0]))
        zta.DisplayFlushCanvas()
    # Consume newly buffered response text. Display it only in output mode;
    # text fetched while inputMode is true is not appended to the screen history.
    s=n2.Response()
    if(len(s) > 0) :
        if(inputMode==False) : 
            ui(s)
    # Read one console character per iteration; zero means no input available.
    ch = zta.ConsoleRead()
    if(ch != 0) :
        # Any typed character returns the UI to input mode. If vision is active,
        # this branch resets the encoder and stops polling it via vlmBusy. It does
        # not explicitly clear graphVLM scheduling or reset an active LLM here.
        if(inputMode == False) :
            ui("\n")
            if vlmBusy :
                n4.Reset()
                vlmBusy = False;
        inputMode = True
        # Enter is ASCII CR (13); backspace below is ASCII 8. Only $LOAD has
        # special command handling in this script; $CLEAR is not implemented.
        if(ch == 13) :
            if userPrompt=="$LOAD" :
                ui("\n")
                ui("PROCESS IMAGE...")
                ui("\n")
                # Release decoder workspace/KV history before vision allocates its
                # workspace. Model weights remain loaded. Start vision with a short
                # slice; subsequent iterations continue it at the bottom of the loop.
                n2.Reset()
                userPrompt = ""
                graphVLM.RunWithTimeout(1)
                vlmBusy = True
                vlmAvail = False
                inputMode = False
            else :
                ui("\n")
                # Reattach the saved image for every question, because n2.Reset()
                # after each completed answer clears the decoder's previous context.
                if(vlmAvail) :
                    n2.VisionPrompt(t2)
                # Queue this question, then start/resume generation through graphLLM.
                n2.UserPrompt(userPrompt)
                userPrompt = ""
                inputMode = False
                graphLLM.RunWithTimeout(10)
        elif(ch==8) :
            if(len(userPrompt)>0) :
                ui("\b")
                userPrompt = userPrompt[0:len(userPrompt)-1]
        else :
            ui(chr(ch))
            userPrompt = userPrompt+chr(ch)

    # Give vision polling priority while an image is being processed.
    # After completion, release its workspace and mark saved embeddings usable.
    if(vlmBusy) :
        if graphVLM.IsBusy() :
            graphVLM.RunWithTimeout(40)
        else :
            ui("\n")
            ui("ASK ANYTHING ABOUT THE IMAGE...")
            ui("\n")
            n4.Reset() # Release vision workspace; t2 remains valid.
            vlmBusy = False
            vlmAvail = True
            inputMode = True
    # Continue the decoder in 40ms slices. Its response text is collected
    # near the start of the next loop iteration.
    elif(graphLLM.IsBusy()) :
        graphLLM.RunWithTimeout(40)
    else :
        if(inputMode==False) :
            # We have the full response ready...
            inputMode=True
            #Code below is example when the model returning structured responses for function calling
            #if "!LED_ON" in lines[0]:
            #    zta.SetLed(15)
            #elif "!LED_OFF" in lines[0] :
            #    zta.SetLed(0)
            # Answer is finished: free decoder workspace and forget the context since we dont have enough
            # on the Arty7 for long chat history,
            # but retain model weights and the separately owned saved image tensor.
            n2.Reset()
            ui("\n")
# Normal button exit: return console control, then delete registered zta
# graphs, nodes and tensors, including model storage owned by the nodes.
# DeleteAll may wait for graph work to finish. These final lines are not in
# a try/finally block, so this script does not guarantee them after an exception.
zta.ConsoleCapture(False)
zta.DeleteAll()

