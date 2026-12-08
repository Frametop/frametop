// ONNX Runtime models on float tensors, through ORT's C API. The library is opened at run time (dlopen), so
// ft-hands only needs it when a setting asks for an ONNX model (track/questhands.h): without one nothing here
// runs. Research only: no model Frametop ships is an ONNX file.
// The wrapper follows UmeFrame's (MIT, github.com/Minty245/UmeFrame, its ONNX session wrapper).
#pragma once

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct Tensor {
    std::string name;
    std::vector<int64_t> shape;
    std::vector<float> data;
};

class OrtModel {
public:
    OrtModel();
    ~OrtModel();
    OrtModel(const OrtModel &) = delete;
    OrtModel &operator=(const OrtModel &) = delete;

    // Opens libonnxruntime.so at LIB (once per process; the first call's LIB wins). False with ERR if it isn't
    // there or is older than the C API these headers describe.
    static bool open_runtime(const std::string &lib, std::string &err);
    // THREADS: this model's intra-op threads.
    bool load(const std::string &path, int threads, std::string &err);
    // Runs with INPUTS (names and shapes as the model's) and fills OUTPUTS (their names set by the caller).
    bool run(const std::vector<Tensor *> &inputs, const std::vector<Tensor *> &outputs, std::string &err);
    bool has_output(const std::string &name) const;
    std::vector<std::string> input_names() const;
    std::vector<std::string> output_names() const;
    std::vector<int64_t> input_shape(const std::string &name) const;   // -1 for a dynamic dimension

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};
