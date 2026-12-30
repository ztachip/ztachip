//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]
//
// Author: Vuong Nguyen
//
// Licensed under the Apache License, Version 2.0 (the "License");
// you may not use this file except IN compliance with the License.
// You may obtain a copy of the License at
//
// http://www.apache.org/licenses/LICENSE-2.0
//
// Unless required by applicable law or agreed to IN writing, software
// distributed under the License is distributed on an "AS IS" BASIS,
// WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
// See the License for the specific language governing permissions and
// limitations under the License.
//------------------------------------------------------------------------------

#include <time.h>
#include <stdarg.h>
//#include <unistd.h>
#include <assert.h>
#include "ztalib.h"
#include "../src/soc.h"
#include "tensor.h"
#include "graph.h"

// Execution graph object

static Graph *M_graphLst[GRAPH_MAX_INSTANCE]={0,0};

GraphPollFunc Graph::M_pollFunc=0;

Graph::Graph() {
   int queue;
   for(queue=0;queue < GRAPH_MAX_INSTANCE;queue++) {
      if(!M_graphLst[queue])
         break;
   }
   assert(queue < GRAPH_MAX_INSTANCE);
   assert(!M_graphLst[queue]);
   M_graphLst[queue]=this;
   m_nextNodeToSchedule=-1;
   m_timeElapsed=0;
   m_queue=queue;
}

Graph::~Graph() {
   M_graphLst[m_queue]=0;
}

// Clear all the nodes from graph

ZtaStatus Graph::Clear() {
   m_nextNodeToSchedule=-1;
   m_nodes.clear();
   return ZtaStatusOk;
}

// Add a GraphNode to the Graph
// Execution order of GraphNodes are same order as they are being added
// to Graph...

ZtaStatus Graph::Add(GraphNode *node) {
   m_nodes.push_back(node);
   return ZtaStatusOk;
}

// Verify the graph
// Verify each nodes in the graph

ZtaStatus Graph::Verify() {
   for(int i=0;i < (int)m_nodes.size();i++) {
      if(m_nodes[i]->Verify() != ZtaStatusOk)
         return ZtaStatusFail;
   }
   return ZtaStatusOk;
}

// Prepare the graph nodes for execution...
// GraphNodes are scheduled in the order they are pushed to the
// Graph

ZtaStatus Graph::Prepare() {
   if(m_nextNodeToSchedule < 0) {
      // Begin of a scheduling...
      m_nextNodeToSchedule=0;
      return ZtaStatusOk;
   } else {
      return ZtaStatusFail;
   }
}

// Drain commands already submitted without calling Execute again. In
// particular, do not restart a reset encoder merely to retire its graph.
ZtaStatus Graph::Abort() {
   while(!ztaIsJobQueueDone(m_queue)) {}
   m_nextNodeToSchedule=-1;
   m_timeElapsed=0;
   return ZtaStatusOk;
}

// A pending step can mean a slice was submitted or its job is still in
// flight. Give short steps the rest of the window, including queue waits.
// Check the clock between steps only. An individual step can overrun.
// A zero budget polls once so a cheap display can refresh between steps.
ZtaStatus Graph::RunFor(int budgetMs) {
   if(budgetMs<=0)
      return run(budgetMs);
   const uint32_t start=TimeGet();
   int remaining=budgetMs;
   for(;;) {
      ZtaStatus rc=run(remaining);
      if(rc!=ZtaStatusPending)
         return rc;
      const uint32_t elapsed=TimeGet()-start; // Unsigned for timer wrap.
      if(elapsed>=(uint32_t)budgetMs)
         return ZtaStatusPending;
      remaining=budgetMs-(int)elapsed;
   }
}

// Execute graph

ZtaStatus Graph::run(int timeout) {
   ZtaStatus rc;
   if(m_nextNodeToSchedule < 0)
      return ZtaStatusOk;
   while(m_nextNodeToSchedule < (int)m_nodes.size()) {
      rc=m_nodes[m_nextNodeToSchedule]->Execute(m_queue,timeout);
      if(rc==ZtaStatusPending)
         break;
      if(rc!=ZtaStatusOk)
         return rc;
      m_nextNodeToSchedule++;
      if(timeout>=0)
         break;
   }
   if(ztaIsJobQueueDone(m_queue) &&
      (m_nextNodeToSchedule >= (int)m_nodes.size())) {
      // Done...
      m_nextNodeToSchedule=-1;
      m_timeElapsed = 0;
      return ZtaStatusOk;
   } else
      return ZtaStatusPending;
}

GraphNode::GraphNode() {
}

GraphNode::~GraphNode() {
}

GraphNodeType GraphNode::GetType() {
   return GraphNodeTypeProcessing;
}


// Allocate and return the next request id

uint32_t GraphNode::GetJobId(int queue) {
   return ztaGetNextJobId(queue);
}

bool GraphNode::AllRequestAreCompleted(int queue) {
   return ztaIsJobQueueDone(queue);
}

