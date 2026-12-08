#include "ortrun.h"

#include <onnxruntime_c_api.h>

#include <dlfcn.h>

#include <mutex>

namespace {

const OrtApi *g_api = nullptr;
OrtEnv *g_env = nullptr;

void ignore(OrtStatus *s) {
    if (s) g_api->ReleaseStatus(s);
}

bool ok(OrtStatus *s, std::string &err) {
    if (!s) return true;
    err = g_api->GetErrorMessage(s);
    g_api->ReleaseStatus(s);
    return false;
}

}  // namespace

struct OrtModel::Impl {
    ::OrtSession *session = nullptr;
    OrtMemoryInfo *mem = nullptr;
    ~Impl() {
        if (session) g_api->ReleaseSession(session);
        if (mem) g_api->ReleaseMemoryInfo(mem);
    }
};

OrtModel::OrtModel() : impl_(std::make_unique<Impl>()) {}
OrtModel::~OrtModel() = default;

bool OrtModel::open_runtime(const std::string &lib, std::string &err) {
    static std::once_flag once;
    static std::string why;
    std::call_once(once, [&] {
        void *h = dlopen(lib.c_str(), RTLD_NOW | RTLD_LOCAL);
        if (!h) {
            why = std::string("can't open ONNX Runtime: ") + dlerror();
            return;
        }
        using GetBase = const OrtApiBase *(*)();
        auto base = reinterpret_cast<GetBase>(dlsym(h, "OrtGetApiBase"));
        const OrtApi *api = base ? base()->GetApi(ORT_API_VERSION) : nullptr;
        if (!api) {
            why = lib + ": no ONNX Runtime C API version " + std::to_string(ORT_API_VERSION) + " (" +
                  (base ? base()->GetVersionString() : "not ONNX Runtime") + ")";
            return;
        }
        g_api = api;
        if (OrtStatus *s = g_api->CreateEnv(ORT_LOGGING_LEVEL_WARNING, "ft-hands", &g_env)) {
            why = g_api->GetErrorMessage(s);
            g_api->ReleaseStatus(s);
            g_api = nullptr;
        }
    });
    if (!g_api) err = why;
    return g_api != nullptr;
}

bool OrtModel::load(const std::string &path, int threads, std::string &err) {
    if (!g_api) {
        err = "ONNX Runtime isn't open";
        return false;
    }
    OrtSessionOptions *opts = nullptr;
    if (!ok(g_api->CreateSessionOptions(&opts), err)) return false;
    ignore(g_api->SetIntraOpNumThreads(opts, threads));
    ignore(g_api->SetInterOpNumThreads(opts, 1));
    // no busy-waiting between runs: the tracker's other threads and SteamVR need the cores
    ignore(g_api->AddSessionConfigEntry(opts, "session.intra_op.allow_spinning", "0"));
    ignore(g_api->AddSessionConfigEntry(opts, "session.inter_op.allow_spinning", "0"));
    ignore(g_api->SetSessionGraphOptimizationLevel(opts, ORT_ENABLE_ALL));
    const bool good = ok(g_api->CreateSession(g_env, path.c_str(), opts, &impl_->session), err) &&
                      ok(g_api->CreateCpuMemoryInfo(OrtArenaAllocator, OrtMemTypeDefault, &impl_->mem), err);
    g_api->ReleaseSessionOptions(opts);
    if (!good) err = path + ": " + err;
    return good;
}

bool OrtModel::run(const std::vector<Tensor *> &inputs, const std::vector<Tensor *> &outputs, std::string &err) {
    if (!impl_->session) {
        err = "model not loaded";
        return false;
    }
    std::vector<OrtValue *> in(inputs.size(), nullptr), out(outputs.size(), nullptr);
    std::vector<const char *> in_names, out_names;
    bool good = true;
    for (size_t i = 0; i < inputs.size() && good; ++i) {
        Tensor *t = inputs[i];
        in_names.push_back(t->name.c_str());
        good = ok(g_api->CreateTensorWithDataAsOrtValue(impl_->mem, t->data.data(), t->data.size() * sizeof(float),
                                                        t->shape.data(), t->shape.size(),
                                                        ONNX_TENSOR_ELEMENT_DATA_TYPE_FLOAT, &in[i]),
                  err);
    }
    for (Tensor *t : outputs) out_names.push_back(t->name.c_str());
    if (good)
        good = ok(g_api->Run(impl_->session, nullptr, in_names.data(), in.data(), in.size(), out_names.data(),
                             out_names.size(), out.data()),
                  err);
    for (size_t i = 0; i < outputs.size() && good; ++i) {
        float *data = nullptr;
        OrtTensorTypeAndShapeInfo *info = nullptr;
        good = ok(g_api->GetTensorMutableData(out[i], reinterpret_cast<void **>(&data)), err) &&
               ok(g_api->GetTensorTypeAndShape(out[i], &info), err);
        if (!good) break;
        size_t dims = 0, count = 0;
        ignore(g_api->GetDimensionsCount(info, &dims));
        outputs[i]->shape.assign(dims, 0);
        ignore(g_api->GetDimensions(info, outputs[i]->shape.data(), dims));
        ignore(g_api->GetTensorShapeElementCount(info, &count));
        g_api->ReleaseTensorTypeAndShapeInfo(info);
        outputs[i]->data.assign(data, data + count);
    }
    for (OrtValue *v : in)
        if (v) g_api->ReleaseValue(v);
    for (OrtValue *v : out)
        if (v) g_api->ReleaseValue(v);
    return good;
}

std::vector<std::string> OrtModel::input_names() const {
    std::vector<std::string> names;
    if (!impl_->session) return names;
    OrtAllocator *alloc = nullptr;
    ignore(g_api->GetAllocatorWithDefaultOptions(&alloc));
    size_t n = 0;
    ignore(g_api->SessionGetInputCount(impl_->session, &n));
    for (size_t i = 0; i < n; ++i) {
        char *nm = nullptr;
        if (!g_api->SessionGetInputName(impl_->session, i, alloc, &nm) && nm) {
            names.push_back(nm);
            ignore(g_api->AllocatorFree(alloc, nm));
        }
    }
    return names;
}

std::vector<std::string> OrtModel::output_names() const {
    std::vector<std::string> names;
    if (!impl_->session) return names;
    OrtAllocator *alloc = nullptr;
    ignore(g_api->GetAllocatorWithDefaultOptions(&alloc));
    size_t n = 0;
    ignore(g_api->SessionGetOutputCount(impl_->session, &n));
    for (size_t i = 0; i < n; ++i) {
        char *nm = nullptr;
        if (!g_api->SessionGetOutputName(impl_->session, i, alloc, &nm) && nm) {
            names.push_back(nm);
            ignore(g_api->AllocatorFree(alloc, nm));
        }
    }
    return names;
}

bool OrtModel::has_output(const std::string &name) const {
    for (const std::string &n : output_names())
        if (n == name) return true;
    return false;
}

std::vector<int64_t> OrtModel::input_shape(const std::string &name) const {
    std::vector<int64_t> shape;
    if (!impl_->session) return shape;
    OrtAllocator *alloc = nullptr;
    ignore(g_api->GetAllocatorWithDefaultOptions(&alloc));
    size_t n = 0;
    ignore(g_api->SessionGetInputCount(impl_->session, &n));
    for (size_t i = 0; i < n; ++i) {
        char *nm = nullptr;
        if (g_api->SessionGetInputName(impl_->session, i, alloc, &nm) || !nm) continue;
        const bool match = name == nm;
        ignore(g_api->AllocatorFree(alloc, nm));
        if (!match) continue;
        OrtTypeInfo *ti = nullptr;
        const OrtTensorTypeAndShapeInfo *info = nullptr;
        if (!g_api->SessionGetInputTypeInfo(impl_->session, i, &ti) && ti &&
            !g_api->CastTypeInfoToTensorInfo(ti, &info) && info) {
            size_t dims = 0;
            ignore(g_api->GetDimensionsCount(info, &dims));
            shape.assign(dims, 0);
            ignore(g_api->GetDimensions(info, shape.data(), dims));
        }
        if (ti) g_api->ReleaseTypeInfo(ti);
        break;
    }
    return shape;
}
