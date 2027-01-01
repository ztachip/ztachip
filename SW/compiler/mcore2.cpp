 
//----------------------------------------------------------------------------
// Copyright [2014] [Ztachip Technologies Inc]c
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

//
// This file parse FPU commands from .m files
//

#include <stdio.h>
#include <stdlib.h>
#include <ctype.h>
#include <string>
#include <vector>
#include <assert.h>
#include "../base/zta.h"
#include "ast.h"
#include "ident.h"
#include "instruction.h"
#include "mcore.h"

// Different FPU instruction end mode

#define END_DONE  ';'
#define END_CONT  '.'

//
// Scan a FPU command
//
// FPU command have this syntax
//
//    FPU.XXX(p1=v1,p2=v2,...); // End of sequence of FPU operations
//
//    FPU.XXX(p1=v1,p2=v2,...)...; // FPU operation is part of a sequence of commands, more to follow
//
//    FPU.XXX(p1=v1,p2=v2,...):::; // FPU operation is part of a sequence of commands, more to follow, 
//                                    but dont wait for this operation to be completed before moving to next one.

static char *parse(char *line,
                  char &end,
                  std::string &opcode,
                  std::vector<std::string> &names,
                  std::vector<std::string> &parms,
                  std::vector<std::string> &parmsteps,
                  std::vector<std::string> &types,
                  std::vector<bool> &isPointers)
{
   char name[MAX_LINE];
   char temp[MAX_LINE];
   char type[MAX_LINE];
   int count;
   bool isPointer;
   char *p,*p2,*p3,*p4;

   line = cMcore::skipWS(line);
   line = cMcore::scan_name(line, name);
   opcode = name;
   line = cMcore::skipWS(line);
   p = temp;
   if (*line != '(')
      error(cMcore::M_currLine, "syntax error");

   line++;
   count = 1;
   *p = 0;
   while (*line) {
      if (*line == ')') {
         count--;
         if (count == 0) {
            *p = 0;
            break;
         }
      } else if (*line == '(')
         count++;
      *p = *line;
      line++;
      p++;
   }
   if (*line == 0)
      error(cMcore::M_currLine, "syntax error");

   // We have the content within the bracket, now extract the parameters
   
   line++;
   line = cMcore::skipWS(line);
   
   p = temp;
   
   while(p) {
      p = cMcore::skipWS(p);
      if(*p==0)
         break;
      p = cMcore::scan_name(p,name);
      p = cMcore::skipWS(p);
      if(*p != '=')
         error(cMcore::M_currLine, "syntax error");
      p++;
      p = cMcore::skipWS(p);
      p2 = strstr(p,",");
      if(p2)
         *p2 = 0;

      if(*p=='(') {
         p++;
         strcpy(type,p);
         p3 = strstr(type,")");
         if(!p3)
            error(cMcore::M_currLine, "syntax error");
         *p3 = 0;
         p = p3+1;
         if(strstr(type,"*"))
            isPointer=true;
         else
            isPointer=false;
         strtok(type," *");
      } else {
         type[0] = 0;
         isPointer=false;
      }
      isPointers.push_back(isPointer);
      types.push_back(cMcore::skipWS(type));
      names.push_back(cMcore::skipWS(name));
      p = cMcore::skipWS(p);
      // Extract step parameter if any...
      p4=strstr(p,":");
      if(!p4) {
         parms.push_back(p);
         parmsteps.push_back("");
      } else {
         *p4=0;
         p4++;
         parms.push_back(p);
         parmsteps.push_back((*p4==0)?"":p4);
      }
      p = p2?(p2+1):0;
   }

   //
   // Commas between commands stay visible to processLine. An ellipsis
   // keeps the legacy continuation across separate C statements.
   // 
   if(*line==',') {
      end = END_CONT;
      return line;
   }
   if(*line==';' || *line==0)
      end = END_DONE; // This command terminates a sequence of commands or this is a single command sequence
   else if(*line=='.')
      end = END_CONT; // This command is part of a sequence, there are more commands to follow.
   else
      error(cMcore::M_currLine, "syntax error");  
   while(*line && *line != ';') {
      line++;
   }
   return line;
} 

//----------------------
// Generate the FPU command execution
//-----------------------

static std::string fpuOperation(uint32_t opcode)
{
   std::string op;
   switch (opcode & ~(FPU_EXE_FLOOR | FPU_EXE_ABS))
   {
      case FPU_EXE_PROGRAM_SPU: op = "FPU_EXE_PROGRAM_SPU"; break;
      case FPU_EXE_MAC:        op = "FPU_EXE_MAC"; break;
      case FPU_EXE_GROUP_MAX:  op = "FPU_EXE_GROUP_MAX"; break;
      case FPU_EXE_RECIPROCAL: op = "FPU_EXE_RECIPROCAL"; break;
      case FPU_EXE_SUM:        op = "FPU_EXE_SUM"; break;
      case FPU_EXE_EXP:        op = "FPU_EXE_EXP"; break;
      case FPU_EXE_MAX:        op = "FPU_EXE_MAX"; break;
      case FPU_EXE_FMA:        op = "FPU_EXE_FMA"; break;
      case FPU_EXE_INVSQRT:    op = "FPU_EXE_INVSQRT"; break;
      default: error(cMcore::M_currLine, "Unknown FPU opcode");
   }
   if (opcode & FPU_EXE_FLOOR)
      op += " | FPU_EXE_FLOOR";
   if (opcode & FPU_EXE_ABS)
      op += " | FPU_EXE_ABS";
   // ZTAM_GREG adds its first argument to a base without wrapping it.
   return (opcode & (FPU_EXE_FLOOR | FPU_EXE_ABS)) ? "(" + op + ")" : op;
}

static void genEXE(FILE *out, uint32_t opcode, char end, char *repeat, int map=-1)
{
   const std::string op = fpuOperation(opcode);
   assert(end == END_DONE || end == END_CONT);
   // Keep a large or negative repeat expression from setting a map tag.
   std::string value = repeat ? std::string("(((uint32_t)(") + repeat + ") & 0xffffu) << 1)" : "";
   if (end == END_DONE)
      value += repeat ? " | 1" : "1";
   else if (!repeat)
      value = "0";
   if (map >= 0)
      value += " | FPU_EXE_REMAP(" + std::to_string(map) + ")";
   cMcore::emit(out, "ZTAM_GREG(%s, REG_FPU_EXE, 0) = %s;  /* %s */", op.c_str(), value.c_str(),
                end == END_DONE ? "End sequence" : "Continue sequence");
   if (end == END_DONE)
      cMcore::emit(out, "ZTA_TRACE_RUN(%u) = DP_OPCODE_FPU_EXE;", cMcore::traceTag());
}

static void genCount(FILE *out, bool vector, const std::string &count)
{
   cMcore::emit(out, "zta_fpu[%s] = (uint32_t)(%s);",
                vector ? "FPU_SET_P_CNTV" : "FPU_SET_P_CNT", count.c_str());
}

//--------------------------
// Generate FPU parameter description
//---------------------------

static void genParm(FILE *out,uint32_t _attr,std::string &type,std::string &parm,std::string &parmstep,bool isPointer) {
   char *e;
   bool _isConstant=false;
   bool _isConstantFloat=false;
   float _v=0;
   int v2 = 0;

   std::string reg;
   switch (_attr)
   {
      case FPU_SET_P_A:  reg = "FPU_SET_P_A"; break;
      case FPU_SET_P_B:  reg = "FPU_SET_P_B"; break;
      case FPU_SET_P_C:  reg = "FPU_SET_P_C"; break;
      case FPU_SET_P_C2: reg = "FPU_SET_P_C2"; break;
      case FPU_SET_P_X:  reg = "FPU_SET_P_X"; break;
      case FPU_SET_P_Y:  reg = "FPU_SET_P_Y"; break;
      default: error(cMcore::M_currLine, "Unknown FPU operand");
   }
   const char *width = 0;
   if (type.empty() || strcasecmp(type.c_str(),"float")==0)
      width = "FPU_SET_W_FP32";
   else if (strcasecmp(type.c_str(),"bfloat")==0)
      width = "FPU_SET_W_BFLOAT";
   else if (strcasecmp(type.c_str(),"int32")==0)
      width = "FPU_SET_W_INT32";
   else if (strcasecmp(type.c_str(),"float16")==0)
      width = "FPU_SET_W_FP16";
   else if (strcasecmp(type.c_str(),"int16")==0)
      width = "FPU_SET_W_INT16";

   if (width) {
      reg += " | ";
      reg += width;
      reg += isPointer ? " | FPU_SET_M_ADDR" : " | FPU_SET_M_VALUE";
   } else {
      if (isPointer)
         error(cMcore::M_currLine, "Invalid parameter type.");
      reg += " | (" + type + ")";
   }

   if (!isPointer) {
      _v = strtof(parm.c_str(),&e);
      if(e==parm.c_str())
         _isConstant = false;
      else {
         _isConstant = true;
         if(strcasestr(parm.c_str(),".") || strcasestr(parm.c_str(),"e"))
            _isConstantFloat = true;
         else {
            _isConstantFloat = false;
            v2 = (int)_v;
         }
      }
   }

   if (!_isConstant) {
      std::string value = parm;
      if (!parmstep.empty())
         value = "(uint32_t)(((" + parmstep + ") << SRAM_DEPTH) + (uint32_t)(" + parm + "))";
      if (!isPointer && strcasecmp(type.c_str(), "float") == 0)
         cMcore::emit(out, "zta_fpu[%s] = *((uint32_t *)&(%s));", reg.c_str(), value.c_str());
      else
         cMcore::emit(out, "zta_fpu[%s] = (uint32_t)(%s);", reg.c_str(), value.c_str());
   } else if (_isConstantFloat) {
      uint32_t bits;
      memcpy(&bits, &_v, sizeof(bits));
      cMcore::emit(out, "zta_fpu[%s] = 0x%08x;  /* %.9g */", reg.c_str(), bits, _v);
   } else {
      cMcore::emit(out, "zta_fpu[%s] = %d;", reg.c_str(), v2);
   }
}

//--------------
// Generate
//   FPU.FMA-> y=a+sum(c*x1[i]*x2[i])
//   FPU.FMA.FLOOR-> y=a+sum(floor(c*x1[i]*x2[i]))
//   FPU.FMA.ABS-> y=a+sum(abs(c*x1[i]*x2[i]))
//---------------

static int scan_fma(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool a_valid=false;
   bool x1_valid=false;
   bool x2_valid=false;
   bool c_valid=false;
   uint32_t postProc=0;
   bool vector=false;
   char *repeat=0;

   if(strcasestr(opcode.c_str(),"FLOOR")) {
      postProc=FPU_EXE_FLOOR;
   }
   if(strcasestr(opcode.c_str(),"ABS")) {
      postProc+=FPU_EXE_ABS;
   }
   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"a")==0) {
            _attr = FPU_SET_P_C2;
            a_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x1")==0) {
            _attr = FPU_SET_P_X;
            x1_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x2")==0) {
            _attr = FPU_SET_P_Y;
            x2_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"c")==0) {
            _attr = FPU_SET_P_C;
            c_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }

   if(!y_valid)
      error(cMcore::M_currLine, "Missing parameter");
   if(!c_valid && !x1_valid && !x2_valid)
      error(cMcore::M_currLine, "Missing parameter");
   cMcore::emit(out, "zta_fpu[FPU_SET_P_B | FPU_SET_W_FP32 | FPU_SET_M_VALUE] = 0;");
   genEXE(out,FPU_EXE_FMA+postProc,end,repeat);
   return 0;
}

//--------------
// Generate 
//   FPU.MAC       --> y[i] = a+c*x1[i]*x2[i]
//   FPU.MAC.FLOOR --> y[i] = floor(a+c*x1[i]*x2[i])
//   FPU.MAC.ABS   --> y[i] = abs(a+c*x1[i]*x2[i])
//---------------

static int scan_mac(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end, int map)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool a_valid=false;
   bool x1_valid=false;
   bool x2_valid=false;
   bool c_valid=false;
   uint32_t postProc=0;
   bool vector=false;
   char *repeat=0;

   if(strcasestr(opcode.c_str(),"FLOOR")) {
      postProc=FPU_EXE_FLOOR;
   }
   if(strcasestr(opcode.c_str(),"ABS")) {
      postProc+=FPU_EXE_ABS;
   }
   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            if (map>=0) {
               if (!isPointers[i] || strcasecmp(types[i].c_str(),"int8"))
                  error(cMcore::M_currLine,"Mapped MAC needs y=(int8 *) at a two-byte aligned address");
               // Round exactly as an INT16 MAC. EXE selects the SPU and
               // the packed byte writeback after the conversion.
               types[i]="int16";
            }
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"a")==0) {
            _attr = FPU_SET_P_B;
            a_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x1")==0) {
            _attr = FPU_SET_P_X;
            x1_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x2")==0) {
            _attr = FPU_SET_P_Y;
            x2_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"c")==0) {
            _attr = FPU_SET_P_C;
            c_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(!y_valid)
      error(cMcore::M_currLine, "Missing parameter");
   if(!c_valid && !x1_valid && !x2_valid)
      error(cMcore::M_currLine, "Missing parameter");
   genEXE(out,FPU_EXE_MAC+postProc,end,repeat,map);
   return 0;
}

//--------------
// Generate 
//   FPU.EXP --> y[i]=2**x[i] where x[i] is INT8 number
//---------------

static int scan_exp(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool x_valid=false;
   uint32_t oc;
   bool vector=false;
   char *repeat=0;

   oc = FPU_EXE_EXP;

   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x")==0) {           
            _attr = FPU_SET_P_B;
            x_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(!y_valid || !x_valid)
      error(cMcore::M_currLine, "Missing parameter");
   genEXE(out,oc,end,repeat);
   return 0;
}

//--------------
// Generate 
//   FPU.RECIPROCAL --> approximate y=1/x
//---------------

static int scan_reciprocal(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool x_valid=false;
   uint32_t oc;
   bool vector=false;
   char *repeat=0;

   oc = FPU_EXE_RECIPROCAL;

   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x")==0) {          
            _attr = FPU_SET_P_B;
            x_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(!y_valid || !x_valid)
      error(cMcore::M_currLine, "Missing parameter");
   genEXE(out,oc,end,repeat);
   return 0;
}

//--------------
// Generate 
//   FPU.INVSQRT --> approximate y=1/sqrt(x)
//---------------

static int scan_invsqrt(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool x_valid=false;
   uint32_t oc;
   bool vector=false;
   char *repeat=0;

   oc = FPU_EXE_INVSQRT;

   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }

   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x")==0) {          
            _attr = FPU_SET_P_B;
            x_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(!y_valid || !x_valid)
      error(cMcore::M_currLine, "Missing parameter");
   genEXE(out,oc,end,repeat);
   return 0;
}

//--------------
// Generate 
//    FPU.MAX --> y=Max(a,max(x[i])) 
//    FPU.MAX.ABS --> y=Max(a,max(abs(x[i])))
// If g parameter present, then this is to find max per group
// of g elements
//---------------

static int scan_max(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool abs=false;
   bool y_valid=false;
   bool x_valid=false;
   bool a_valid=false;
   bool group_valid=false;
   uint32_t postProc=0;
   bool vector=false;
   char *repeat=0;

   if(strcasestr(opcode.c_str(),"ABS")) {
      postProc = FPU_EXE_ABS;
      abs=true;
   }
   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x")==0) {          
            _attr = FPU_SET_P_B;
            x_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"A")==0) {          
            _attr = FPU_SET_P_C;
            a_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"g")==0) {          
            _attr = FPU_SET_P_C;
            group_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(a_valid && group_valid)
      error(cMcore::M_currLine, "Invalid parameter");
   if(!y_valid || !x_valid)
      error(cMcore::M_currLine, "Missing parameter");
   if(!a_valid && !group_valid) {
      // Set initial max value smallest value possible
      if(abs)
         cMcore::emit(out, "zta_fpu[FPU_SET_P_C | FPU_SET_W_FP32 | FPU_SET_M_VALUE] = 0;");
      else
         cMcore::emit(out, "zta_fpu[FPU_SET_P_C | FPU_SET_W_FP32 | FPU_SET_M_VALUE] = 0xFF7FFFFF;");
   }
   genEXE(out,(group_valid?FPU_EXE_GROUP_MAX:FPU_EXE_MAX)+postProc,end,repeat);
   return 0;
}

//--------------
// Generate command
//    FPU.SUM --> y=A+sum(x[i])
//    FPU.SUM.ABS -> y=A+sum(abs(x[i]))
//---------------

static int scan_sum(
   FILE *out,
   std::string &opcode,
   std::vector<std::string> &names,
   std::vector<std::string> &parms,
   std::vector<std::string> &parmsteps,
   std::vector<std::string> &types,
   std::vector<bool> &isPointers,
   char end)
{
   uint32_t _attr=0;
   int i;
   bool y_valid=false;
   bool x_valid=false;
   bool a_valid=false;
   uint32_t postProc=0;
   bool vector=false;
   char *repeat=0;

   if(strcasestr(opcode.c_str(),"ABS")) {
      postProc = FPU_EXE_ABS;
   }
   if(strcasestr(opcode.c_str(),TOKEN_FPU_VECTOR)) {
      vector = true;
   }
   for(i=0;i < (int)names.size();i++) {
      if(strcasecmp(names[i].c_str(),"R")==0) {
         repeat = (char *)parms[i].c_str();
      } else if(strcasecmp(names[i].c_str(),"N")==0) {
         genCount(out, vector, parms[i]);
      } else {
         if(strcasecmp(names[i].c_str(),"y")==0) {
            _attr = FPU_SET_P_A;
            y_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"x")==0) {          
            _attr = FPU_SET_P_B;
            x_valid = true;
         }
         else if(strcasecmp(names[i].c_str(),"A")==0) {          
            _attr = FPU_SET_P_C;
            a_valid = true;
         }
         else
            error(cMcore::M_currLine, "Invalid parameter");
         genParm(out,_attr,types[i],parms[i],parmsteps[i],isPointers[i]);
      }
   }
   if(!y_valid || !x_valid)
      error(cMcore::M_currLine, "Missing parameter");
   if(!a_valid) {
      cMcore::emit(out, "zta_fpu[FPU_SET_P_C | FPU_SET_W_FP32 | FPU_SET_M_VALUE] = 0;");
   }
   genEXE(out,FPU_EXE_SUM+postProc,end,repeat);
   return 0;
}

//--------------
// Generate FPU.XXX command
//---------------

char *cMcore::scan_fpu(FILE *out, char *line) {
   std::string opcode;
   std::vector<std::string> names;
   std::vector<std::string> parms;
   std::vector<std::string> parmsteps;
   std::vector<std::string> types;
   std::vector<bool> isPointers;
   char end;

   // The map belongs to this EXE word only. Do not retain parser state
   // across a comma, a legacy continuation, or a change of HART.
   int map=-1;
   line=skipWS(line);
   if (!strncasecmp(line,TOKEN_REMAP,strlen(TOKEN_REMAP))) {
      line=skipWS(line+strlen(TOKEN_REMAP));
      if (*line!='(') error(M_currLine,"Expected REMAP(0..3)");
      line=skipWS(line+1);
      if (*line<'0' || *line>'3') error(M_currLine,"Expected a fixed map ID from 0 to 3");
      map=*line-'0';
      line=skipWS(line+1);
      if (*line!=')') error(M_currLine,"Expected a single map ID");
      line=skipWS(line+1);
   }
   line = parse(line,end,opcode,names,parms,parmsteps,types,isPointers);
   if (map>=0 && strcasecmp(opcode.c_str(),"FPU.V.MAC"))
      error(M_currLine,"REMAP requires FPU.V.MAC");
   if (!strcasecmp(opcode.c_str(),"FPU.PROGRAM_SPU")) {
      // Use the scalar X reader for raw pairs of signed halfwords.
      // No destination register, arithmetic or implicit default values.
      if (end!=END_DONE || !M_beginBlock || names.size()!=2 ||
          strcasecmp(names[0].c_str(),"src") || strcasecmp(names[1].c_str(),"maps") ||
          !parmsteps[0].empty() || !parmsteps[1].empty())
         error(M_currLine,"Expected standalone FPU.PROGRAM_SPU(src=address,maps=count)");
      genCount(out,false,"(" + parms[1] + ")*SPU_SIZE");
      std::string word="int32";
      genParm(out,FPU_SET_P_X,word,parms[0],parmsteps[0],true);
      genEXE(out,FPU_EXE_PROGRAM_SPU,end,nullptr);
      return line;
   }
   if(strcasestr(opcode.c_str(),TOKEN_FPU_FMA)) {
      if(scan_fma(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;
   }
   else if(strcasestr(opcode.c_str(),TOKEN_FPU_MAC)) {
      if(scan_mac(out,opcode,names,parms,parmsteps,types,isPointers,end,map) != 0)
         return 0;
   }
   else if(strcasestr(opcode.c_str(),TOKEN_FPU_EXP)) {
      if(scan_exp(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;   
   } else if(strcasestr(opcode.c_str(),TOKEN_FPU_RECIPROCAL)) {
      if(scan_reciprocal(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;
   } else if(strcasestr(opcode.c_str(),TOKEN_FPU_INVSQRT)) {
      if(scan_invsqrt(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;   
   } else if(strcasestr(opcode.c_str(),TOKEN_FPU_MAX)) {
      if(scan_max(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;  
   } else if(strcasestr(opcode.c_str(),TOKEN_FPU_SUM)) {
      if(scan_sum(out,opcode,names,parms,parmsteps,types,isPointers,end) != 0)
         return 0;  
   } else {
      error(cMcore::M_currLine, "Undefined opcode");
   }
   return line;
}


