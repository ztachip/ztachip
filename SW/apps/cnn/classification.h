// SPDX-License-Identifier: Apache-2.0
#pragma once
#include "cnn.h"

// A classifier only interprets the live score tensor. Every operation,
// including channel attention and the final affine layers, is shared.
class GraphNodeClassification : public GraphNodeCNN {
public:
    struct Prediction { int id; float score; const char *label; };
    static constexpr int TopK=5;
    ZtaStatus Create(TENSOR *input,const char *id="MOBILENETV3");
    // Results become valid after completion. Labels borrow the resident ZUF.
    const Prediction &Result(int rank) const { return top[rank]; }
protected:
    bool Configure(cnn::Model &m) override;
    void Decode(int queue) override;
private:
    Prediction top[TopK]={};
    const char *labels=nullptr;
};
