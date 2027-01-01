// SPDX-License-Identifier: Apache-2.0
#pragma once
#include <filesystem>
#include <fstream>

// A PC replay executes one whole operator at a time, including the
// scalar Gen1 attention check. Snapshot its output immediately. Later
// operators reuse arena offsets, so dumping the arena after decode would
// lose most intermediate values. No tensor logging runs on the target.
template<class Node>
class TensorProbe : public Node {
    std::ofstream stream;
    unsigned next=0;

    void append(unsigned id) {
        auto &m=*this->model;
        stream.write((const char *)m.ptr(id),m.t[id].bytes());
    }
public:
    bool record(const std::filesystem::path &path) {
        stream.open(path,std::ios::binary);
        return bool(stream);
    }

    ZtaStatus Execute(int queue,int mode) override {
        ZtaStatus status=Node::Execute(queue,mode);
        if(!stream.is_open() || status==ZtaStatusFail) return status;
        auto &m=*this->model;
        if(status==ZtaStatusPending) {
            if(next>=m.config.ops) return ZtaStatusFail;
            // The first convolution reads the packed input and writes
            // to a separate allocation. Both are live at this point.
            if(!next) append(0);
            append(m.ops[next++].out);
        } else {
            if(next!=m.config.ops) return ZtaStatusFail;
            stream.close();
        }
        return stream?status:ZtaStatusFail;
    }
};
