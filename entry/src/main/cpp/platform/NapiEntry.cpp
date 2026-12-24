#include "platform/OhosAppHost.h"
#include "platform/OhosLog.h"

#include <ace/xcomponent/native_interface_xcomponent.h>
#include <napi/native_api.h>
#include <rawfile/raw_file_manager.h>
#include <mutex>
#include <string>

namespace {

std::mutex g_nativeEventTsfnMutex;
napi_threadsafe_function g_nativeEventTsfn = nullptr;

void NapiNativeEventCallJs(napi_env env, napi_value jsCallback, void* /*context*/, void* data) {
    std::string* event = static_cast<std::string*>(data);
    if (env != nullptr && jsCallback != nullptr && event != nullptr) {
        napi_value arg = nullptr;
        napi_create_string_utf8(env, event->c_str(), event->size(), &arg);
        napi_value undefinedVal = nullptr;
        napi_get_undefined(env, &undefinedVal);
        napi_call_function(env, undefinedVal, jsCallback, 1, &arg, nullptr);
    }
    delete event;
}

void PushNativeEventToJs(const std::string& event) {
    std::string* payload = new std::string(event);
    std::lock_guard<std::mutex> lock(g_nativeEventTsfnMutex);
    if (g_nativeEventTsfn == nullptr) {
        delete payload;
        return;
    }
    const napi_status st = napi_call_threadsafe_function(
        g_nativeEventTsfn, payload, napi_tsfn_nonblocking);
    if (st != napi_ok) {
        delete payload;
    }
}

std::string ReadStringArg(napi_env env, napi_value val) {
    size_t len = 0;
    if (napi_get_value_string_utf8(env, val, nullptr, 0, &len) != napi_ok) {
        return {};
    }
    std::string out(len, '\0');
    size_t copied = 0;
    napi_get_value_string_utf8(env, val, out.data(), len + 1, &copied);
    return out;
}

napi_value NapiInitPlatform(napi_env env, napi_callback_info info) {
    size_t argc = 4;
    napi_value args[4]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);

    NativeResourceManager* resMgr = nullptr;
    if (argc >= 1) {
        resMgr = OH_ResourceManager_InitNativeResourceManager(env, args[0]);
    }
    const std::string filesDir = argc >= 2 ? ReadStringArg(env, args[1]) : "";
    const std::string cacheDir = argc >= 3 ? ReadStringArg(env, args[2]) : "";
    const std::string deviceType = argc >= 4 ? ReadStringArg(env, args[3]) : "unknown";

    const bool ok = fvm::OhosAppHost::Instance().InitPlatform(resMgr, filesDir, cacheDir, deviceType);
    napi_value ret = nullptr;
    napi_get_boolean(env, ok, &ret);
    return ret;
}

napi_value NapiOnLifecycle(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    if (argc >= 1) {
        fvm::OhosAppHost::Instance().OnLifecycle(ReadStringArg(env, args[0]));
    }
    return nullptr;
}

napi_value NapiOnDisplayMetrics(napi_env env, napi_callback_info info) {
    size_t argc = 5;
    napi_value args[5]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    int32_t w = 1920, h = 1080, foldStatus = 0, foldMode = 0;
    double density = 2.0;
    if (argc >= 1) napi_get_value_int32(env, args[0], &w);
    if (argc >= 2) napi_get_value_int32(env, args[1], &h);
    if (argc >= 3) napi_get_value_double(env, args[2], &density);
    if (argc >= 4) napi_get_value_int32(env, args[3], &foldStatus);
    if (argc >= 5) napi_get_value_int32(env, args[4], &foldMode);
    fvm::OhosAppHost::Instance().OnDisplayMetrics(w, h, static_cast<float>(density), foldStatus, foldMode);
    return nullptr;
}

napi_value NapiSetPaused(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    bool paused = false;
    if (argc >= 1) napi_get_value_bool(env, args[0], &paused);
    fvm::OhosAppHost::Instance().SetPaused(paused);
    return nullptr;
}

napi_value NapiPlayTestSfx(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    double freq = 587.33;
    if (argc >= 1) {
        napi_valuetype t = napi_undefined;
        napi_typeof(env, args[0], &t);
        if (t == napi_number) {
            napi_get_value_double(env, args[0], &freq);
        }
    }
    fvm::OhosAppHost::Instance().PlayTestSfx(static_cast<float>(freq));
    return nullptr;
}

napi_value NapiGetRuntimeStats(napi_env env, napi_callback_info /*info*/) {
    const auto s = fvm::OhosAppHost::Instance().GetStats();
    napi_value obj = nullptr;
    napi_create_object(env, &obj);

    auto setDouble = [&](const char* k, double v) {
        napi_value nv = nullptr;
        napi_create_double(env, v, &nv);
        napi_set_named_property(env, obj, k, nv);
    };
    auto setInt = [&](const char* k, int64_t v) {
        napi_value nv = nullptr;
        napi_create_int64(env, v, &nv);
        napi_set_named_property(env, obj, k, nv);
    };
    auto setBool = [&](const char* k, bool v) {
        napi_value nv = nullptr;
        napi_get_boolean(env, v, &nv);
        napi_set_named_property(env, obj, k, nv);
    };
    auto setStr = [&](const char* k, const std::string& v) {
        napi_value nv = nullptr;
        napi_create_string_utf8(env, v.c_str(), v.size(), &nv);
        napi_set_named_property(env, obj, k, nv);
    };

    setDouble("fps", s.fps);
    setInt("logicTicks", static_cast<int64_t>(s.logicTicks));
    setInt("drawCalls", s.drawCalls);
    setInt("quads", static_cast<int64_t>(s.quads));
    setInt("vramBytes", static_cast<int64_t>(s.vramBytes));
    setInt("asyncDecodedPages", static_cast<int64_t>(s.asyncDecodedPages));
    setStr("glVersion", s.gpuCaps.version);
    setStr("glRenderer", s.gpuCaps.renderer);
    setStr("glVendor", s.gpuCaps.vendor);
    setInt("esMajor", s.gpuCaps.esMajor);
    setInt("esMinor", s.gpuCaps.esMinor);
    setBool("astcSupported", s.gpuCaps.astcLdrSupported);
    setInt("maxTextureSize", s.gpuCaps.maxTextureSize);
    setInt("maxTextureUnits", s.gpuCaps.maxTextureUnits);
    setBool("audioActive", s.audioActive);
    setBool("gamePerfActive", s.gamePerfActive);
    setInt("surfaceWidth", s.surfaceWidth);
    setInt("surfaceHeight", s.surfaceHeight);
    return obj;
}

napi_value NapiImportSaveJson(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);
    const std::string json = argc >= 1 ? ReadStringArg(env, args[0]) : "";
    const bool ok = fvm::OhosAppHost::Instance().ImportSaveJson(json);
    napi_value ret = nullptr;
    napi_get_boolean(env, ok, &ret);
    return ret;
}

napi_value NapiExportPcV19SaveJson(napi_env env, napi_callback_info /*info*/) {
    const std::string json = fvm::OhosAppHost::Instance().ExportPcV19SaveJson();
    napi_value ret = nullptr;
    napi_create_string_utf8(env, json.c_str(), json.size(), &ret);
    return ret;
}

napi_value NapiPollPendingSavePickerAction(napi_env env, napi_callback_info /*info*/) {
    const std::string action = fvm::OhosAppHost::Instance().PollPendingSavePickerAction();
    napi_value ret = nullptr;
    napi_create_string_utf8(env, action.c_str(), action.size(), &ret);
    return ret;
}

napi_value NapiRegisterNativeEventListener(napi_env env, napi_callback_info info) {
    size_t argc = 1;
    napi_value args[1]{};
    napi_get_cb_info(env, info, &argc, args, nullptr, nullptr);

    napi_threadsafe_function oldTsfn = nullptr;
    if (argc >= 1) {
        napi_valuetype type = napi_undefined;
        napi_typeof(env, args[0], &type);
        if (type == napi_function) {
            napi_value resourceName = nullptr;
            napi_create_string_utf8(env, "fvm_native_event", NAPI_AUTO_LENGTH, &resourceName);
            napi_threadsafe_function tsfn = nullptr;
            const napi_status st = napi_create_threadsafe_function(
                env,
                args[0],
                nullptr,
                resourceName,
                64,
                1,
                nullptr,
                nullptr,
                nullptr,
                NapiNativeEventCallJs,
                &tsfn);
            if (st == napi_ok && tsfn != nullptr) {
                std::lock_guard<std::mutex> lock(g_nativeEventTsfnMutex);
                oldTsfn = g_nativeEventTsfn;
                g_nativeEventTsfn = tsfn;
            }
        }
    }
    if (oldTsfn != nullptr) {
        napi_release_threadsafe_function(oldTsfn, napi_tsfn_release);
    }
    fvm::OhosAppHost::Instance().SetNativeEventCallback(PushNativeEventToJs);
    return nullptr;
}

napi_value NapiOnBackPress(napi_env env, napi_callback_info /*info*/) {
    const bool consumed = fvm::OhosAppHost::Instance().OnBackPress();
    napi_value ret = nullptr;
    napi_get_boolean(env, consumed, &ret);
    return ret;
}

EXTERN_C_START
static napi_value Init(napi_env env, napi_value exports) {
    napi_property_descriptor desc[] = {
        {"initPlatform", nullptr, NapiInitPlatform, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"onLifecycle", nullptr, NapiOnLifecycle, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"onDisplayMetrics", nullptr, NapiOnDisplayMetrics, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"setPaused", nullptr, NapiSetPaused, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"playTestSfx", nullptr, NapiPlayTestSfx, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"getRuntimeStats", nullptr, NapiGetRuntimeStats, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"importSaveJson", nullptr, NapiImportSaveJson, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"exportPcV19SaveJson", nullptr, NapiExportPcV19SaveJson, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"pollPendingSavePickerAction", nullptr, NapiPollPendingSavePickerAction, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"registerNativeEventListener", nullptr, NapiRegisterNativeEventListener, nullptr, nullptr, nullptr, napi_default, nullptr},
        {"onBackPress", nullptr, NapiOnBackPress, nullptr, nullptr, nullptr, napi_default, nullptr},
    };
    napi_define_properties(env, exports, sizeof(desc) / sizeof(desc[0]), desc);

    // Auto-bind OH_NativeXComponent when loaded by XComponent(libraryname: 'fvm_native')
    napi_value exportInstance = nullptr;
    if (napi_get_named_property(env, exports, OH_NATIVE_XCOMPONENT_OBJ, &exportInstance) == napi_ok &&
        exportInstance != nullptr) {
        OH_NativeXComponent* xComp = nullptr;
        if (napi_unwrap(env, exportInstance, reinterpret_cast<void**>(&xComp)) == napi_ok && xComp != nullptr) {
            fvm::OhosAppHost::Instance().AttachXComponent(xComp);
        }
    }
    FVM_LOGI("fvm_native NAPI module initialized");
    return exports;
}
EXTERN_C_END

static napi_module fvmNativeModule = {
    .nm_version = 1,
    .nm_flags = 0,
    .nm_filename = nullptr,
    .nm_register_func = Init,
    .nm_modname = "fvm_native",
    .nm_priv = nullptr,
    .reserved = {0},
};

} // namespace

extern "C" __attribute__((constructor)) void RegisterFvmNativeModule(void) {
    napi_module_register(&fvmNativeModule);
}
