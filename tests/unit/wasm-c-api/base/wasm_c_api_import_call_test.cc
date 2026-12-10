/*
 * Copyright (C) 2026 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* Test matrix: an import called by a wasm module or by the host
 *
 * The host can provide a function to a module in several ways, and the module
 * or the host can call it in several ways.  The runtime has a code path for
 * each combination and it is easy to forget one, so every combination is
 * tested.
 *
 * The matrix is TARGET x ENTRY x RUN MODE.
 *
 * 1. TARGET: the function that is called.  Each one is a function of
 *    wasm-apps/import_call.wat with the type (i32) -> (i32).  The result of
 *    every target is different, so a result tells which function ran.
 *
 *    name        what it is                                        result
 *    ----------  ------------------------------------------------  ----------
 *    local       a function of the module                          x + 100
 *    capi        wasm-c-api callback (wasm_func_new)               x + 1
 *    capi_env    wasm-c-api callback with an env argument          x + 2
 *                (wasm_func_new_with_env)
 *    native      native function registered with the signature     x + 3
 *                "(i)i"
 *    native_ns   native function registered with no signature      x + 4
 *                (_ns = "no signature")
 *    native_str  native function registered with the signature     strlen + 5
 *                "($)i" (_str = "string parameter").  The runtime
 *                checks the string offset and passes a native
 *                pointer, so the function reads the string.
 *    raw         raw native function (the arguments are an         x + 6
 *                array of uint64) registered with "(i)i"
 *    raw_ns      raw native function, no signature                 x + 7
 *    raw_str     raw native function, signature "($)i"             strlen + 8
 *    multi       wasm-c-api callback with two results,             x + 1,
 *                tested by its own suite                           x * 3
 *
 *    A signature tells the runtime how to convert the parameters, so with and
 *    without one are different cases.  The functions with a string parameter
 *    read the string they get, so they fail when the pointer was not
 *    converted.  Their argument is the offset of the string in the memory of
 *    the module ("hello" at 16); the others get 10.
 *
 * 2. ENTRY: how the function is reached.  1 and 2 run inside the module, 3 to
 *    5 start from the host.
 *
 *    1  direct_call            "call" in the module
 *    2  call_indirect          "call_indirect" in the module, through the table
 *    3  runtime_call_wasm      wasm_runtime_call_wasm() on an export
 *    4  func_call              wasm_func_call() on an export
 *    5  runtime_call_indirect  wasm_runtime_call_indirect() on a table element
 *
 *    The host can only call an import when the module re-exports it, so the
 *    exports "reexport_<target>" are what 3 and 4 call for an import.  A test
 *    of 1 or 2 starts from the export "direct_<target>" or "indirect", which
 *    the host calls with wasm_func_call().
 *
 * 3. RUN MODE: classic-interp, fast-interp, aot and llvm-jit.  The CMake file
 *    builds this suite once for each of them.  The aot mode loads the .aot
 *    fixtures compiled by wamrc, the other modes load the .wasm fixtures.
 *
 * Which test covers which part:
 *
 *    WasmCApiImportCallTest        all targets except multi, entries 1 to 5
 *    WasmCApiImportCallMultiTest   multi, entries 1 to 5
 *    wasm_runtime_import_call_test.cc
 *                                  the instance created through the runtime
 *                                  API: no wasm-c-api target, no entry 4
 *
 * Every test is a gtest TEST_P over the targets, so a failure reads like
 * "Targets/WasmCApiImportCallTest.direct_call/raw_ns".
 *
 * The test instance is created through wasm-c-api.  The natives are
 * registered before the module is loaded, which is when they are linked.  The
 * wasm-c-api functions are given to wasm_instance_new(); an import that is
 * linked already only gets a placeholder extern.
 */

#include "c_api_test_fixture.h"
#include "import_call_common.h"
#include "wasm_c_api_internal.h"

using namespace import_call;

namespace {

/* The wasm-c-api callbacks count their calls, and count the ones that were
   not given the arguments they expect. */
struct CallbackState {
    int calls = 0;
    int bad_calls = 0;
};

CallbackState g_state;

/* (i32) -> (i32) */
wasm_trap_t *
host_capi(const wasm_val_vec_t *args, wasm_val_vec_t *results)
{
    g_state.calls++;
    if (args->size != 1 || args->data[0].kind != WASM_I32
        || results->size != 1) {
        g_state.bad_calls++;
        return nullptr;
    }

    results->data[0] = val_i32(args->data[0].of.i32 + kCApiAdd);
    results->num_elems = 1;
    return nullptr;
}

/* The same, with an env argument that has to be the one given at creation. */
wasm_trap_t *
host_capi_env(void *env, const wasm_val_vec_t *args, wasm_val_vec_t *results)
{
    g_state.calls++;
    if (env != &g_state || args->size != 1 || args->data[0].kind != WASM_I32
        || results->size != 1) {
        g_state.bad_calls++;
        return nullptr;
    }

    results->data[0] = val_i32(args->data[0].of.i32 + kCApiEnvAdd);
    results->num_elems = 1;
    return nullptr;
}

/* (i32) -> (i32, i32): the argument plus one, and the argument times three.
   The results fit in two cells, which is all the interpreters copy back from
   a wasm-c-api import. */
wasm_trap_t *
host_multi(const wasm_val_vec_t *args, wasm_val_vec_t *results)
{
    g_state.calls++;
    if (args->size != 1 || args->data[0].kind != WASM_I32
        || results->size != 2) {
        g_state.bad_calls++;
        return nullptr;
    }

    int32_t v = args->data[0].of.i32;
    results->data[0] = val_i32(v + 1);
    results->data[1] = val_i32(v * 3);
    results->num_elems = 2;
    return nullptr;
}

class WasmCApiImportCallTest
  : public CApiTestBase
  , public ::testing::WithParamInterface<Target>
{
  protected:
    void SetUp() override
    {
        CApiTestBase::SetUp();
        g_state = CallbackState();

        ASSERT_TRUE(register_host_natives());

        module.init(store, "import_call");
        ASSERT_NE(nullptr, module.get());

        capi_type = wasm_functype_new_1_1(wasm_valtype_new_i32(),
                                          wasm_valtype_new_i32());
        wasm_valtype_t *multi_param[1] = { wasm_valtype_new_i32() };
        wasm_valtype_t *multi_result[2] = { wasm_valtype_new_i32(),
                                            wasm_valtype_new_i32() };
        wasm_valtype_vec_t multi_params, multi_results;
        wasm_valtype_vec_new(&multi_params, 1, multi_param);
        wasm_valtype_vec_new(&multi_results, 2, multi_result);
        multi_type = wasm_functype_new(&multi_params, &multi_results);
        ASSERT_NE(nullptr, capi_type);
        ASSERT_NE(nullptr, multi_type);

        /* One extern per import, in the order of the import section.  The
           natively linked imports are already linked and only need a
           placeholder. */
        wasm_importtype_vec_t import_types;
        wasm_module_imports(module.get(), &import_types);

        std::vector<wasm_extern_t *> list;
        for (size_t i = 0; i < import_types.num_elems; i++) {
            wasm_importtype_t *import_type = import_types.data[i];
            const wasm_name_t *field = wasm_importtype_name(import_type);
            /* The size of a wasm_name_t includes the terminating NUL. */
            std::string name(field->data);
            wasm_func_t *func = nullptr;

            if (wasm_importtype_is_linked(import_type)) {
                list.push_back(wasm_extern_new_empty(store, WASM_EXTERN_FUNC));
                continue;
            }

            if (name == "f")
                func = wasm_func_new(store, capi_type, host_capi);
            else if (name == "f_env")
                func = wasm_func_new_with_env(store, capi_type, host_capi_env,
                                              &g_state, nullptr);
            else if (name == "multi")
                func = wasm_func_new(store, multi_type, host_multi);
            ASSERT_NE(nullptr, func) << name;
            list.push_back(wasm_func_as_extern(func));
        }
        wasm_importtype_vec_delete(&import_types);
        wasm_extern_vec_new(&imports, list.size(), list.data());

        instance.init(store, module.get(), &imports);
        ASSERT_NE(nullptr, instance.get());

        module_inst = instance.get()->inst_comm_rt;
        exec_env = wasm_runtime_create_exec_env(module_inst, 64 * 1024);
        ASSERT_NE(nullptr, exec_env);
    }

    void TearDown() override
    {
        if (exec_env)
            wasm_runtime_destroy_exec_env(exec_env);
        instance.reset();
        /* The vector owns the externs; the types have to outlive them. */
        wasm_extern_vec_delete(&imports);
        wasm_functype_delete(capi_type);
        wasm_functype_delete(multi_type);
        module.reset();
        unregister_host_natives();
        CApiTestBase::TearDown();
    }

    wasm_func_t *export_func(const std::string &name)
    {
        return wasm_extern_as_func(instance.export_by_name(name.c_str()));
    }

    /* wasm_func_call() the export `name` with the i32 `values`; one i32 result
       goes to `out`. */
    void call_i32(const std::string &name, std::vector<int32_t> values,
                  int32_t *out)
    {
        wasm_func_t *func = export_func(name);
        ASSERT_NE(nullptr, func) << name;

        std::vector<wasm_val_t> params;
        for (int32_t v : values)
            params.push_back(val_i32(v));
        wasm_val_t result = { 0 };
        wasm_val_vec_t args = { params.size(), params.data(), params.size(),
                                sizeof(wasm_val_t), nullptr };
        wasm_val_vec_t results = { 1, &result, 1, sizeof(wasm_val_t), nullptr };

        EXPECT_EQ(nullptr, wasm_func_call(func, &args, &results)) << name;
        EXPECT_EQ(WASM_I32, result.kind) << name;
        *out = result.of.i32;
    }

    /* wasm_func_call() the (i32) -> (i32, i32) export `name`. */
    void expect_multi(const std::string &name, int32_t x)
    {
        wasm_func_t *func = export_func(name);
        ASSERT_NE(nullptr, func) << name;

        wasm_val_t param = val_i32(x);
        wasm_val_t result[2] = { { 0 }, { 0 } };
        wasm_val_vec_t args = { 1, &param, 1, sizeof(wasm_val_t), nullptr };
        wasm_val_vec_t results = { 2, result, 2, sizeof(wasm_val_t), nullptr };

        EXPECT_EQ(nullptr, wasm_func_call(func, &args, &results)) << name;
        EXPECT_EQ(WASM_I32, result[0].kind) << name;
        EXPECT_EQ(x + 1, result[0].of.i32) << name;
        EXPECT_EQ(WASM_I32, result[1].kind) << name;
        EXPECT_EQ(x * 3, result[1].of.i32) << name;
    }

    /* A wasm-c-api callback ran as many times as `calls`, with the arguments
       it expects. */
    void expect_callback_calls(const Target &target, int calls)
    {
        if (!target.is_capi)
            return;
        EXPECT_EQ(calls, g_state.calls);
        EXPECT_EQ(0, g_state.bad_calls);
    }

    FixtureModule module;
    FixtureInstance instance;
    wasm_functype_t *capi_type = nullptr;
    wasm_functype_t *multi_type = nullptr;
    wasm_extern_vec_t imports = { 0, nullptr, 0, 0, nullptr };
    wasm_module_inst_t module_inst = nullptr;
    wasm_exec_env_t exec_env = nullptr;
};

/* 1 */
TEST_P(WasmCApiImportCallTest, direct_call)
{
    const Target &target = GetParam();
    int32_t result = 0;

    call_i32(std::string("direct_") + target.name, { target.arg }, &result);
    EXPECT_EQ(target.expect, result);
    expect_callback_calls(target, 1);
}

/* 2 */
TEST_P(WasmCApiImportCallTest, call_indirect)
{
    const Target &target = GetParam();
    int32_t result = 0;

    call_i32("indirect", { target.arg, (int32_t)target.elem }, &result);
    EXPECT_EQ(target.expect, result);
    expect_callback_calls(target, 1);
}

/* 3 */
TEST_P(WasmCApiImportCallTest, runtime_call_wasm_of_a_re_exported_function)
{
    const Target &target = GetParam();
    wasm_function_inst_t func = wasm_runtime_lookup_function(
        module_inst, (std::string("reexport_") + target.name).c_str());
    ASSERT_NE(nullptr, func);

    uint32_t argv[2] = { (uint32_t)target.arg, 0 };
    ASSERT_TRUE(wasm_runtime_call_wasm(exec_env, func, 1, argv))
        << wasm_runtime_get_exception(module_inst);
    EXPECT_EQ(target.expect, (int32_t)argv[0]);
    expect_callback_calls(target, 1);
}

/* 4 */
TEST_P(WasmCApiImportCallTest, func_call_of_a_re_exported_function)
{
    const Target &target = GetParam();
    int32_t result = 0;

    call_i32(std::string("reexport_") + target.name, { target.arg }, &result);
    EXPECT_EQ(target.expect, result);
    expect_callback_calls(target, 1);
}

/* 5 */
TEST_P(WasmCApiImportCallTest, runtime_call_indirect)
{
    const Target &target = GetParam();
    uint32_t argv[2] = { (uint32_t)target.arg, 0 };

    ASSERT_TRUE(wasm_runtime_call_indirect(exec_env, target.elem, 1, argv))
        << wasm_runtime_get_exception(module_inst);
    EXPECT_EQ(target.expect, (int32_t)argv[0]);
    expect_callback_calls(target, 1);
}

INSTANTIATE_TEST_SUITE_P(Targets, WasmCApiImportCallTest,
                         ::testing::ValuesIn(kTargets), TargetName());

/* The import with two results */
class WasmCApiImportCallMultiTest : public WasmCApiImportCallTest
{};

TEST_P(WasmCApiImportCallMultiTest, direct_call)
{
    expect_multi("direct_multi", kMultiArg);
    EXPECT_EQ(1, g_state.calls);
    EXPECT_EQ(0, g_state.bad_calls);
}

TEST_P(WasmCApiImportCallMultiTest, call_indirect)
{
    expect_multi("indirect_multi", kMultiArg);
    EXPECT_EQ(1, g_state.calls);
    EXPECT_EQ(0, g_state.bad_calls);
}

TEST_P(WasmCApiImportCallMultiTest, runtime_call_wasm_of_a_re_exported_function)
{
    wasm_function_inst_t func =
        wasm_runtime_lookup_function(module_inst, "reexport_multi");
    ASSERT_NE(nullptr, func);

    uint32_t argv[2] = { (uint32_t)kMultiArg, 0 };
    ASSERT_TRUE(wasm_runtime_call_wasm(exec_env, func, 1, argv))
        << wasm_runtime_get_exception(module_inst);
    EXPECT_EQ(kMultiArg + 1, (int32_t)argv[0]);
    EXPECT_EQ(kMultiArg * 3, (int32_t)argv[1]);
    EXPECT_EQ(1, g_state.calls);
    EXPECT_EQ(0, g_state.bad_calls);
}

TEST_P(WasmCApiImportCallMultiTest, func_call_of_a_re_exported_function)
{
    expect_multi("reexport_multi", kMultiArg);
    EXPECT_EQ(1, g_state.calls);
    EXPECT_EQ(0, g_state.bad_calls);
}

TEST_P(WasmCApiImportCallMultiTest, runtime_call_indirect)
{
    uint32_t argv[2] = { (uint32_t)kMultiArg, 0 };

    ASSERT_TRUE(wasm_runtime_call_indirect(exec_env, kMultiElem, 1, argv))
        << wasm_runtime_get_exception(module_inst);
    EXPECT_EQ(kMultiArg + 1, (int32_t)argv[0]);
    EXPECT_EQ(kMultiArg * 3, (int32_t)argv[1]);
    EXPECT_EQ(1, g_state.calls);
    EXPECT_EQ(0, g_state.bad_calls);
}

/* The suite needs a parameter; the only one is the import itself. */
INSTANTIATE_TEST_SUITE_P(Targets, WasmCApiImportCallMultiTest,
                         ::testing::Values(Target{ "multi", 0, 0, 9, true }),
                         TargetName());

} // namespace
