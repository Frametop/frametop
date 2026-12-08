#include "backends/ort_session.h"

#include <onnxruntime_c_api.h>

#include <mutex>

namespace fht {

namespace {

const OrtApi* api() {
    static const OrtApi* a = OrtGetApiBase()->GetApi(ORT_API_VERSION);
    return a;
}

void ignore(OrtStatus* s) {
    if (s) api()->ReleaseStatus(s);
}

OrtEnv* env() {
    static OrtEnv* e = nullptr;
    static std::once_flag once;
    std::call_once(once, [] { ignore(api()->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "fht", &e)); });
    return e;
}

// Converts an OrtStatus to an error string (and frees it). Returns true if there was no error.
bool ok(OrtStatus* s, std::string& error) {
    if (!s) return true;
    error = api()->GetErrorMessage(s);
    api()->ReleaseStatus(s);
    return false;
}

}  // namespace

struct OrtSession::Impl {
    ::OrtSession* session = nullptr;
    OrtMemoryInfo* mem = nullptr;
    ~Impl() {
        if (session) api()->ReleaseSession(session);
        if (mem) api()->ReleaseMemoryInfo(mem);
    }
};

OrtSession::OrtSession() : impl_(std::make_unique<Impl>()) {}
OrtSession::~OrtSession() = default;

bool OrtSession::load(const std::string& path, int threads, std::string& error) {
    if (!api()) {
        error = "ONNX Runtime API version mismatch";
        return false;
    }
    if (!env()) {
        error = "can't create the ONNX Runtime environment";
        return false;
    }
    OrtSessionOptions* opts = nullptr;
    if (!ok(api()->CreateSessionOptions(&opts), error)) return false;
    ignore(api()->SetIntraOpNumThreads(opts, threads));
    ignore(api()->SetInterOpNumThreads(opts, 1));
    // No busy-waiting between runs: saves power, and our threads run several sessions side by side.
    ignore(api()->AddSessionConfigEntry(opts, "session.intra_op.allow_spinning", "0"));
    ignore(api()->AddSessionConfigEntry(opts, "session.inter_op.allow_spinning", "0"));
    ignore(api()->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL));
    bool good = ok(api()->CreateSession(env(), path.c_str(), opts, &impl_->session), error) &&
                ok(api()->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &impl_->mem), error);
    api()->ReleaseSessionOptions(opts);
    if (!good) error = path + ": " + error;
    return good;
}

bool OrtSession::run(const std::vector<Tensor*>& inputs, std::vector<Tensor*>& outputs, std::string& error) {
    if (!impl_->session) {
        error = "model not loaded";
        return false;
    }
    std::vector<OrtValue*> in_vals(inputs.size(), nullptr);
    std::vector<const char*> in_names, out_names;
    bool good = true;
    for (size_t i = 0; i < inputs.size() && good; ++i) {
        Tensor* t = inputs[i];
        in_names.push_back(t->name.c_str());
        good = ok(api()->CreateTensorWithDataAsOrtValue(impl_->mem, t->data.data(), t->data.size() * sizeof(float),
                                                        t->shape.data(), t->shape.size(),
                                                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in_vals[i]),
                  error);
    }
    for (auto* t : outputs) out_names.push_back(t->name.c_str());
    std::vector<OrtValue*> out_vals(outputs.size(), nullptr);
    if (good)
        good = ok(api()->Run(impl_->session, nullptr, in_names.data(), in_vals.data(), in_vals.size(),
                             out_names.data(), out_names.size(), out_vals.data()),
                  error);
    for (size_t i = 0; i < outputs.size() && good; ++i) {
        float* data = nullptr;
        OrtTensorTypeAndShapeInfo* info = nullptr;
        good = ok(api()->GetTensorMutableData(out_vals[i], reinterpret_cast<void**>(&data)), error) &&
               ok(api()->GetTensorTypeAndShape(out_vals[i], &info), error);
        if (!good) break;
        size_t dims = 0, count = 0;
        ignore(api()->GetDimensionsCount(info, &dims));
        outputs[i]->shape.assign(dims, 0);
        ignore(api()->GetDimensions(info, outputs[i]->shape.data(), dims));
        ignore(api()->GetTensorShapeElementCount(info, &count));
        api()->ReleaseTensorTypeAndShapeInfo(info);
        outputs[i]->data.assign(data, data + count);
    }
    for (auto* v : in_vals)
        if (v) api()->ReleaseValue(v);
    for (auto* v : out_vals)
        if (v) api()->ReleaseValue(v);
    return good;
}

bool OrtSession::has_output(const std::string& name) const {
    if (!impl_->session) return false;
    OrtAllocator* alloc = nullptr;
    ignore(api()->GetAllocatorWithDefaultOptions(&alloc));
    size_t n = 0;
    ignore(api()->SessionGetOutputCount(impl_->session, &n));
    bool found = false;
    for (size_t i = 0; i < n && !found; ++i) {
        char* nm = nullptr;
        if (api()->SessionGetOutputName(impl_->session, i, alloc, &nm) == nullptr && nm) {
            found = name == nm;
            ignore(api()->AllocatorFree(alloc, nm));
        }
    }
    return found;
}

std::vector<int64_t> OrtSession::input_shape(const std::string& name) const {
    std::vector<int64_t> shape;
    if (!impl_->session) return shape;
    OrtAllocator* alloc = nullptr;
    ignore(api()->GetAllocatorWithDefaultOptions(&alloc));
    size_t n = 0;
    ignore(api()->SessionGetInputCount(impl_->session, &n));
    for (size_t i = 0; i < n; ++i) {
        char* nm = nullptr;
        if (api()->SessionGetInputName(impl_->session, i, alloc, &nm) != nullptr || !nm) continue;
        bool match = name == nm;
        ignore(api()->AllocatorFree(alloc, nm));
        if (!match) continue;
        OrtTypeInfo* ti = nullptr;
        const OrtTensorTypeAndShapeInfo* info = nullptr;
        if (api()->SessionGetInputTypeInfo(impl_->session, i, &ti) == nullptr && ti &&
            api()->CastTypeInfoToTensorInfo(ti, &info) == nullptr && info) {
            size_t dims = 0;
            ignore(api()->GetDimensionsCount(info, &dims));
            shape.assign(dims, 0);
            ignore(api()->GetDimensions(info, shape.data(), dims));
        }
        if (ti) api()->ReleaseTypeInfo(ti);
        break;
    }
    return shape;
}

}  // namespace fht
