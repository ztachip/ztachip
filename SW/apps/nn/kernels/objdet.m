#include <stdbool.h>
#include "../../../base/util.h"
#include "../../../base/ztalib.h"
#include "objdet.h"
#include "objdet.p.img"

// Every kernel module must be declared with line below
>DECLARE_MODULE; 

// SSD class selection. Box decoding and suppression run outside this kernel.

typedef struct {
    uint32_t score; // pointer to score buffer
    uint32_t score_result; // pointer to score result buffer
    uint32_t class_result; // pointer to class result buffer
    int numBoxes; // number of boxes
    int numClasses; // Number of classes 
} RequestObjDet;

// Split the boxes between HARTs at a multiple of eight. A batch has
// NUM_PCORE * NUM_THREAD_PER_CORE * VECTOR_WIDTH boxes (512 on 4 cores).
// Each lane keeps its best score and class in registers across chunks.
// With separate register sets, a yield lets the other HART transfer scores
// while objdet.p scans the current chunk without accessing DDR.
static void objdet(void *_p,int pid) {
    RequestObjDet *req=(RequestObjDet *)_p;
    int batchBox,batchClass;
    int i,j;
    uint32_t score;
    uint32_t score_result;
    uint32_t class_result;
    uint32_t numBoxes;
    int numBoxes2;

    batchBox = NUM_PCORE*NUM_THREAD_PER_CORE*VECTOR_WIDTH;
    batchClass = CLASS_PER_THREAD;
    if(pid==0) {
        numBoxes = ((req->numBoxes/2)/8)*8; // Split on an eight-box boundary.
        score = req->score;
        score_result = req->score_result;
        class_result = req->class_result;
    }
    else {
        numBoxes2=((req->numBoxes/2)/8)*8; // Number of boxes assigned to pid=0
        numBoxes = req->numBoxes - numBoxes2;
        score = req->score+numBoxes2*req->numClasses;
        score_result = req->score_result+numBoxes2;
        class_result = req->class_result+numBoxes2;
    }

    for(i=0;i < numBoxes;i += batchBox) {
        >EXE_LOCKSTEP(objdet::init,NUM_PCORE);
        for(j=0;j < req->numClasses;j += batchClass) {
            // Map [box][class] to [core L][thread K][class I][lane J].
            // CONCURRENT loads register banks in parallel. The bounded
            // read pads missing classes with zero, which cannot win a tie.
            > CONCURRENT DTYPE(UINT8) 
            > FOR(L=0:NUM_PCORE-1) 
            >    FOR(K=0:NUM_THREAD_PER_CORE-1) 
            >       FOR(J=0:VECTOR_WIDTH-1) 
            >          FOR(I=0:CLASS_PER_THREAD-1) 
            >             PCORE(NUM_PCORE)[L].THREAD[K].objdet::score[I][J] 
            > <= 
            > DTYPE(UINT8) 
            > MEM(score,numBoxes,req->numClasses)
            >    [i:i+batchBox-1]
            >       [j:j+batchClass-1];
            
            // Preserve the lane-to-box assignment for every class chunk.

            >EXE_LOCKSTEP(objdet::find_max,NUM_PCORE);
            ztaTaskYield();
        }
        // Gather the two byte arrays in the original box order.
        // The MEM bounds exclude extra lanes in the last batch.

        // Send score_result
        > DTYPE(UINT8) MEM(score_result,numBoxes)[i:i+batchBox-1] 
        > <= 
        > DTYPE(UINT8)
        > FOR(L=0:NUM_PCORE-1) 
        >    FOR(K=0:NUM_THREAD_PER_CORE-1) 
        >       FOR(J=0:VECTOR_WIDTH-1) 
        >          PCORE(NUM_PCORE)[L].THREAD[K].objdet::result[0][J];

        // Send class_result
        > DTYPE(UINT8) MEM(class_result,numBoxes)[i:i+batchBox-1] 
        > <= 
        > DTYPE(UINT8)
        > FOR(L=0:NUM_PCORE-1) 
        >    FOR(K=0:NUM_THREAD_PER_CORE-1) 
        >       FOR(J=0:VECTOR_WIDTH-1) 
        >          PCORE(NUM_PCORE)[L].THREAD[K].objdet::result[1][J];
    }
}

// Read _score[_numBoxes][_numClasses], including class zero. Return
// one byte per box in each of _score_result and _class_result. Wait for
// the queue so the host can consume both arrays on return.

void kernel_objdet_exe(
   unsigned int _req_id,
   unsigned int _score,
   unsigned int _score_result,
   unsigned int _class_result,
   int _numBoxes,
   int _numClasses
)
{
    RequestObjDet req;
    uint32_t resp;

    ztaInitPcore(zta_pcore_img);

    req.score=_score;
    req.score_result=_score_result;
    req.class_result=_class_result;
    req.numBoxes=_numBoxes;
    req.numClasses=_numClasses;

    ztaDualHartExecute(objdet,&req);

    ztaJobDone(_req_id);

    while(!ztaIsJobQueueDone(JOB_QUEUE(_req_id)));
}
