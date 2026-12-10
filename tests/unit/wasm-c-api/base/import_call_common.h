/*
 * Copyright (C) 2026 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

#pragma once

/* What the import call tests share: the functions the host provides, the way
   each of them is registered, and the table of the targets the tests walk.

   A target is one function of import_call.wat.  Each target gives a result of
   its own, so a result shows which function ran. */

#include "gtest/gtest.h"
#include "wasm_export.h"

#include <cstdint>
#include <cstring>
#include <string>

namespace import_call {

constexpr int32_t kLocalAdd = 100;
constexpr int32_t kCApiAdd = 1;
constexpr int32_t kCApiEnvAdd = 2;
constexpr int32_t kNativeAdd = 3;
constexpr int32_t kNativeNoSigAdd = 4;
constexpr int32_t kNativeStrAdd = 5;
constexpr int32_t kRawAdd = 6;
constexpr int32_t kRawNoSigAdd = 7;
constexpr int32_t kRawStrAdd = 8;

/* The offset and the length of the string in the memory of the module. */
constexpr int32_t kStrOffset = 16;
constexpr int32_t kStrLen = 5;

/* One function of the module.  The functions that take a string ignore the
   argument they are given and read the string it points to, so `arg` is the
   string offset for them. */
struct Target {
    const char *name;
    /* The argument of the call */
    int32_t arg;
    /* The result of the call */
    int32_t expect;
    /* The index in the table of the module */
    uint32_t elem;
    /* Whether the function is an import linked through wasm-c-api */
    bool is_capi;
};

/* The targets of the test matrix, described in
   wasm_c_api_import_call_test.cc.  A name ends with _ns when the function is
   registered with no signature, and with _str when its signature is "($)i". */
constexpr Target kTargets[] = {
    { "local", 10, 10 + kLocalAdd, 0, false },
    { "capi", 10, 10 + kCApiAdd, 1, true },
    { "capi_env", 10, 10 + kCApiEnvAdd, 2, true },
    { "native", 10, 10 + kNativeAdd, 3, false },
    { "native_ns", 10, 10 + kNativeNoSigAdd, 4, false },
    { "native_str", kStrOffset, kStrLen + kNativeStrAdd, 5, false },
    { "raw", 10, 10 + kRawAdd, 6, false },
    { "raw_ns", 10, 10 + kRawNoSigAdd, 7, false },
    { "raw_str", kStrOffset, kStrLen + kRawStrAdd, 8, false },
};

/* The table index of the import with two results. */
constexpr uint32_t kMultiElem = 9;

/* The argument of the import with two results, which returns v + 1 and
   v * 3. */
constexpr int32_t kMultiArg = 14;

/* Native functions: (exec_env, params...) -> result */
inline int32_t
host_native(wasm_exec_env_t, int32_t x)
{
    return x + kNativeAdd;
}

inline int32_t
host_native_no_sig(wasm_exec_env_t, int32_t x)
{
    return x + kNativeNoSigAdd;
}

/* Registered with the signature "($)i": `s` is a native pointer. */
inline int32_t
host_native_str(wasm_exec_env_t, const char *s)
{
    return (int32_t)strlen(s) + kNativeStrAdd;
}

/* Raw functions: (exec_env, uint64 *args) */
inline void
host_raw(wasm_exec_env_t, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, x, args);
    native_raw_set_return(x + kRawAdd);
}

inline void
host_raw_no_sig(wasm_exec_env_t, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, x, args);
    native_raw_set_return(x + kRawNoSigAdd);
}

/* Registered with the signature "($)i": the first argument is a native
   pointer. */
inline void
host_raw_str(wasm_exec_env_t, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(const char *, s, args);
    native_raw_set_return((int32_t)strlen(s) + kRawStrAdd);
}

/* The natives are registered before the module is loaded, which is when they
   are linked.  They have to stay registered until the module is gone. */
inline NativeSymbol *
native_symbols()
{
    static NativeSymbol symbols[] = {
        { "f", (void *)host_native, "(i)i", nullptr },
        { "ns", (void *)host_native_no_sig, nullptr, nullptr },
        { "str", (void *)host_native_str, "($)i", nullptr },
    };
    return symbols;
}

inline NativeSymbol *
raw_symbols()
{
    static NativeSymbol symbols[] = {
        { "f", (void *)host_raw, "(i)i", nullptr },
        { "ns", (void *)host_raw_no_sig, nullptr, nullptr },
        { "str", (void *)host_raw_str, "($)i", nullptr },
    };
    return symbols;
}

inline bool
register_host_natives()
{
    return wasm_runtime_register_natives("env_native", native_symbols(), 3)
           && wasm_runtime_register_natives_raw("env_raw", raw_symbols(), 3);
}

inline void
unregister_host_natives()
{
    wasm_runtime_unregister_natives("env_raw", raw_symbols());
    wasm_runtime_unregister_natives("env_native", native_symbols());
}

/* Gives the name of a target to gtest. */
struct TargetName {
    template<class ParamType>
    std::string operator()(
        const ::testing::TestParamInfo<ParamType> &info) const
    {
        return info.param.name;
    }
};

} // namespace import_call
