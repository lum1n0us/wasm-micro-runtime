/*
 * Copyright (C) 2026 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/* Test matrix: an import called by a wasm module or by the host, with the
 * instance created through the runtime API
 *
 * This is the second half of the matrix described in
 * wasm_c_api_import_call_test.cc (TARGET x ENTRY x RUN MODE; read the names
 * of the targets there: _ns is "registered with no signature", _str is
 * "registered with the signature ($)i", a string parameter).  The difference
 * is how the instance is created:
 *
 *    wasm_c_api_import_call_test.cc   wasm_engine_new() and
 *                                     wasm_instance_new()
 *    this file                        wasm_runtime_full_init(),
 *                                     wasm_runtime_load() and
 *                                     wasm_runtime_instantiate()
 *
 * What is left out here, and why:
 *
 *    targets  capi, capi_env, multi.  A wasm-c-api function can only be given
 *             through wasm_instance_new().  Their table elements in
 *             wasm-apps/import_call_native.wat are the local function.
 *    entry 4  wasm_func_call() needs a wasm-c-api instance.
 *
 * What is still tested:
 *
 *    targets  local, native, native_ns, native_str, raw, raw_ns, raw_str
 *    entries  1 direct_call, 2 call_indirect, 3 runtime_call_wasm,
 *             5 runtime_call_indirect
 *
 * The engine matters in the LLVM JIT mode.  wasm_engine_new() sets the JIT
 * option `quick_invoke_c_api_import`, which makes the JIT call an import
 * without a signature as a wasm-c-api function.  Here the option is off, so
 * native_ns and raw_ns go through the runtime dispatch.  The test of the other
 * engine is the only one that can tell the two code paths apart.
 */

#include "c_api_test_fixture.h"
#include "import_call_common.h"
#include "wasm_runtime_common.h"

using namespace import_call;

namespace {

class WasmRuntimeImportCallTest : public ::testing::TestWithParam<Target>
{
  protected:
    void SetUp() override
    {
        RuntimeInitArgs init_args;
        memset(&init_args, 0, sizeof(init_args));
        init_args.mem_alloc_type = Alloc_With_System_Allocator;

#if WASM_ENABLE_JIT != 0
        /* The option stays set once a wasm-c-api engine has been created in
           this process. */
        wasm_runtime_get_llvm_jit_options()->quick_invoke_c_api_import = false;
#endif
        ASSERT_TRUE(wasm_runtime_full_init(&init_args));
        ASSERT_TRUE(register_host_natives());

        binary = read_fixture_file("import_call_native");
        ASSERT_FALSE(binary.empty());

        char error[128] = { 0 };
        module = wasm_runtime_load(binary.data(), (uint32_t)binary.size(),
                                   error, sizeof(error));
        ASSERT_NE(nullptr, module) << error;
        module_inst = wasm_runtime_instantiate(module, 64 * 1024, 64 * 1024,
                                               error, sizeof(error));
        ASSERT_NE(nullptr, module_inst) << error;
        exec_env = wasm_runtime_create_exec_env(module_inst, 64 * 1024);
        ASSERT_NE(nullptr, exec_env);
    }

    void TearDown() override
    {
        if (exec_env)
            wasm_runtime_destroy_exec_env(exec_env);
        if (module_inst)
            wasm_runtime_deinstantiate(module_inst);
        if (module)
            wasm_runtime_unload(module);
        unregister_host_natives();
        wasm_runtime_destroy();
    }

    /* Call the export `name` with the argument of the target. */
    void expect_call(const std::string &name, const Target &target)
    {
        wasm_function_inst_t func =
            wasm_runtime_lookup_function(module_inst, name.c_str());
        ASSERT_NE(nullptr, func) << name;

        uint32_t argv[2] = { (uint32_t)target.arg, (uint32_t)target.elem };
        ASSERT_TRUE(wasm_runtime_call_wasm(exec_env, func,
                                           name == "indirect" ? 2 : 1, argv))
            << name << ": " << wasm_runtime_get_exception(module_inst);
        EXPECT_EQ(target.expect, (int32_t)argv[0]) << name;
    }

    std::vector<uint8_t> binary;
    wasm_module_t module = nullptr;
    wasm_module_inst_t module_inst = nullptr;
    wasm_exec_env_t exec_env = nullptr;
};

/* 1 */
TEST_P(WasmRuntimeImportCallTest, direct_call)
{
    const Target &target = GetParam();
    expect_call(std::string("direct_") + target.name, target);
}

/* 2 */
TEST_P(WasmRuntimeImportCallTest, call_indirect)
{
    expect_call("indirect", GetParam());
}

/* 3 */
TEST_P(WasmRuntimeImportCallTest, call_wasm_of_a_re_exported_function)
{
    const Target &target = GetParam();

    expect_call(std::string("reexport_") + target.name, target);
}

/* 5 */
TEST_P(WasmRuntimeImportCallTest, call_indirect_of_a_table_element)
{
    const Target &target = GetParam();
    uint32_t argv[2] = { (uint32_t)target.arg, 0 };

    ASSERT_TRUE(wasm_runtime_call_indirect(exec_env, target.elem, 1, argv))
        << wasm_runtime_get_exception(module_inst);
    EXPECT_EQ(target.expect, (int32_t)argv[0]);
}

/* The targets of import_call_native.wat: the wasm-c-api imports are not
   there. */
std::vector<Target>
runtime_targets()
{
    std::vector<Target> list;
    for (const Target &target : kTargets) {
        if (!target.is_capi)
            list.push_back(target);
    }
    return list;
}

INSTANTIATE_TEST_SUITE_P(Targets, WasmRuntimeImportCallTest,
                         ::testing::ValuesIn(runtime_targets()), TargetName());

} // namespace
