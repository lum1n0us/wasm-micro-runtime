/*
 * Copyright (C) 2026 Intel Corporation.  All rights reserved.
 * SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
 */

/*
 * Reach a local function and every kind of import in every way a module can.
 * The imports are provided as
 *  - a wasm-c-api function, with and without an env argument
 *  - a native function, registered with a signature, without one, and with a
 *    signature that has a string parameter
 *  - a raw function, registered in the same three ways
 *
 * The ways to reach them are
 *  - a direct call from the module
 *  - call_indirect from the module
 *  - a call from the host, which can only reach an import when the module
 *    re-exports it
 */

#include <inttypes.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "wasm_c_api.h"
#include "wasm_export.h"

#define own

/* Each function gives a different result. */
#define LOCAL_ADD 100
#define CAPI_ADD 1
#define CAPI_ENV_ADD 2
#define NATIVE_ADD 3
#define NATIVE_NO_SIG_ADD 4
#define NATIVE_STR_ADD 5
#define RAW_ADD 6
#define RAW_NO_SIG_ADD 7
#define RAW_STR_ADD 8

/* The string in the memory of the module, and its offset. */
#define STR_OFFSET 16
#define STR_LEN 5

// A wasm-c-api function.
own wasm_trap_t *
capi_callback(const wasm_val_vec_t *args, wasm_val_vec_t *results)
{
    printf("Calling back wasm-c-api function...\n");
    results->data[0].kind = WASM_I32;
    results->data[0].of.i32 = args->data[0].of.i32 + CAPI_ADD;
    return NULL;
}

// A wasm-c-api function with an env argument, here the number to add.
own wasm_trap_t *
capi_env_callback(void *env, const wasm_val_vec_t *args,
                  wasm_val_vec_t *results)
{
    printf("Calling back wasm-c-api function with env...\n");
    results->data[0].kind = WASM_I32;
    results->data[0].of.i32 = args->data[0].of.i32 + *(int32_t *)env;
    return NULL;
}

static int32_t capi_env_add = CAPI_ENV_ADD;

// A native function.
static int32_t
native_callback(wasm_exec_env_t exec_env, int32_t x)
{
    printf("Calling back native function...\n");
    return x + NATIVE_ADD;
}

// A native function registered without a signature.
static int32_t
native_no_sig_callback(wasm_exec_env_t exec_env, int32_t x)
{
    printf("Calling back native function without signature...\n");
    return x + NATIVE_NO_SIG_ADD;
}

// A native function registered with the signature "($)i": the runtime checks
// the string and passes a native pointer.
static int32_t
native_str_callback(wasm_exec_env_t exec_env, const char *s)
{
    printf("Calling back native function with string \"%s\"...\n", s);
    return (int32_t)strlen(s) + NATIVE_STR_ADD;
}

// A raw function: the arguments and the result are in `args`.
static void
raw_callback(wasm_exec_env_t exec_env, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, x, args);

    printf("Calling back raw function...\n");
    native_raw_set_return(x + RAW_ADD);
}

static void
raw_no_sig_callback(wasm_exec_env_t exec_env, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(int32_t, x, args);

    printf("Calling back raw function without signature...\n");
    native_raw_set_return(x + RAW_NO_SIG_ADD);
}

static void
raw_str_callback(wasm_exec_env_t exec_env, uint64_t *args)
{
    native_raw_return_type(int32_t, args);
    native_raw_get_arg(const char *, s, args);

    printf("Calling back raw function with string \"%s\"...\n", s);
    native_raw_set_return((int32_t)strlen(s) + RAW_STR_ADD);
}

static NativeSymbol native_symbols[] = {
    { "f", (void *)native_callback, "(i)i", NULL },
    { "ns", (void *)native_no_sig_callback, NULL, NULL },
    { "str", (void *)native_str_callback, "($)i", NULL },
};

static NativeSymbol raw_symbols[] = {
    { "f", (void *)raw_callback, "(i)i", NULL },
    { "ns", (void *)raw_no_sig_callback, NULL, NULL },
    { "str", (void *)raw_str_callback, "($)i", NULL },
};

/* The functions of the module, in the order of its table. */
static const struct {
    const char *name;
    int32_t arg;
    int32_t expect;
} targets[] = {
    { "local", 10, 10 + LOCAL_ADD },
    { "capi", 10, 10 + CAPI_ADD },
    { "capi_env", 10, 10 + CAPI_ENV_ADD },
    { "native", 10, 10 + NATIVE_ADD },
    { "native_ns", 10, 10 + NATIVE_NO_SIG_ADD },
    { "native_str", STR_OFFSET, STR_LEN + NATIVE_STR_ADD },
    { "raw", 10, 10 + RAW_ADD },
    { "raw_ns", 10, 10 + RAW_NO_SIG_ADD },
    { "raw_str", STR_OFFSET, STR_LEN + RAW_STR_ADD },
};

static own wasm_extern_vec_t exports;

// Call the export `name` with the i32 `params`, and check it returns
// `expected`.
static int
call_and_check(const char *name, wasm_exporttype_vec_t *export_types,
               const wasm_val_t *params, size_t param_count, int32_t expected)
{
    const wasm_func_t *func = NULL;

    for (size_t i = 0; i < export_types->size && i < exports.size; i++) {
        const wasm_name_t *export_name =
            wasm_exporttype_name(export_types->data[i]);

        // The size of a name includes the terminating NUL.
        if (strcmp(export_name->data, name) == 0) {
            func = wasm_extern_as_func(exports.data[i]);
            break;
        }
    }
    if (func == NULL) {
        printf("> Error accessing export %s!\n", name);
        return 1;
    }

    wasm_val_t rs[1] = { WASM_INIT_VAL };
    wasm_val_vec_t args = { param_count, (wasm_val_t *)params, param_count,
                            sizeof(wasm_val_t), NULL };
    wasm_val_vec_t results = WASM_ARRAY_VEC(rs);

    printf("Calling export %s...\n", name);
    own wasm_trap_t *trap = wasm_func_call(func, &args, &results);
    if (trap) {
        printf("> Error calling function!\n");
        wasm_trap_delete(trap);
        return 1;
    }

    printf("> %" PRId32 "\n", rs[0].of.i32);
    if (rs[0].of.i32 != expected) {
        printf("> Unexpected result, expected %" PRId32 "!\n", expected);
        return 1;
    }
    return 0;
}

// Call the export "<prefix><name>" with the argument of the target.
static int
call_target(const char *prefix, size_t target,
            wasm_exporttype_vec_t *export_types)
{
    char name[64];
    wasm_val_t params[1] = { WASM_I32_VAL(targets[target].arg) };

    snprintf(name, sizeof(name), "%s%s", prefix, targets[target].name);
    return call_and_check(name, export_types, params, 1,
                          targets[target].expect);
}

// Call "indirect" with the argument and the table element of the target.
static int
call_target_indirect(size_t target, wasm_exporttype_vec_t *export_types)
{
    wasm_val_t params[2] = { WASM_I32_VAL(targets[target].arg),
                             WASM_I32_VAL((int32_t)target) };

    return call_and_check("indirect", export_types, params, 2,
                          targets[target].expect);
}

int
main(int argc, const char *argv[])
{
    // Initialize.
    printf("Initializing...\n");
    wasm_engine_t *engine = wasm_engine_new();
    wasm_store_t *store = wasm_store_new(engine);

    // The natives are linked when the module is loaded.
    if (!wasm_runtime_register_natives("env_native", native_symbols, 3)
        || !wasm_runtime_register_natives_raw("env_raw", raw_symbols, 3)) {
        printf("> Error registering natives!\n");
        return 1;
    }

    // Load binary.
    printf("Loading binary...\n");
#if WASM_ENABLE_AOT != 0 && WASM_ENABLE_INTERP == 0
    FILE *file = fopen("import_call.aot", "rb");
#else
    FILE *file = fopen("import_call.wasm", "rb");
#endif
    if (!file) {
        printf("> Error loading module!\n");
        return 1;
    }

    int ret = fseek(file, 0L, SEEK_END);
    if (ret == -1) {
        printf("> Error loading module!\n");
        fclose(file);
        return 1;
    }

    long file_size = ftell(file);
    if (file_size == -1) {
        printf("> Error loading module!\n");
        fclose(file);
        return 1;
    }

    ret = fseek(file, 0L, SEEK_SET);
    if (ret == -1) {
        printf("> Error loading module!\n");
        fclose(file);
        return 1;
    }

    wasm_byte_vec_t binary;
    wasm_byte_vec_new_uninitialized(&binary, file_size);
    if (fread(binary.data, file_size, 1, file) != 1) {
        printf("> Error loading module!\n");
        fclose(file);
        return 1;
    }
    fclose(file);

    // Compile.
    printf("Compiling module...\n");
    own wasm_module_t *module = wasm_module_new(store, &binary);
    if (!module) {
        printf("> Error compiling module!\n");
        return 1;
    }

    wasm_byte_vec_delete(&binary);

    // Create the wasm-c-api functions. The natives are linked already, so
    // they only need a placeholder.
    printf("Creating callbacks...\n");
    own wasm_functype_t *func_type =
        wasm_functype_new_1_1(wasm_valtype_new_i32(), wasm_valtype_new_i32());

    wasm_importtype_vec_t import_types;
    wasm_module_imports(module, &import_types);
    wasm_extern_t **externs = calloc(import_types.size, sizeof(*externs));
    if (!externs) {
        printf("> Error allocating imports!\n");
        return 1;
    }
    for (size_t i = 0; i < import_types.size; i++) {
        const wasm_name_t *field = wasm_importtype_name(import_types.data[i]);
        wasm_func_t *func = NULL;

        if (wasm_importtype_is_linked(import_types.data[i])) {
            externs[i] = wasm_extern_new_empty(store, WASM_EXTERN_FUNC);
            continue;
        }

        // The size of a name includes the terminating NUL.
        if (strcmp(field->data, "f") == 0)
            func = wasm_func_new(store, func_type, capi_callback);
        else if (strcmp(field->data, "f_env") == 0)
            func = wasm_func_new_with_env(store, func_type, capi_env_callback,
                                          &capi_env_add, NULL);
        if (!func) {
            printf("> Unexpected import %s!\n", field->data);
            return 1;
        }
        externs[i] = wasm_func_as_extern(func);
    }
    wasm_functype_delete(func_type);

    // Instantiate.
    printf("Instantiating module...\n");
    wasm_extern_vec_t imports = { import_types.size, externs, import_types.size,
                                  sizeof(wasm_extern_t *), NULL };
    own wasm_instance_t *instance =
        wasm_instance_new(store, module, &imports, NULL);
    if (!instance) {
        printf("> Error instantiating module!\n");
        return 1;
    }

    // Extract exports.
    printf("Extracting exports...\n");
    wasm_instance_exports(instance, &exports);
    own wasm_exporttype_vec_t export_types;
    wasm_module_exports(module, &export_types);
    if (exports.size != export_types.size) {
        printf("> Error accessing exports!\n");
        return 1;
    }

    int failed = 0;

    size_t n_targets = sizeof(targets) / sizeof(targets[0]);

    // Call a function from the module.
    for (size_t i = 0; i < n_targets; i++)
        failed |= call_target("direct_", i, &export_types);

    // Call through the table.
    for (size_t i = 0; i < n_targets; i++)
        failed |= call_target_indirect(i, &export_types);

    // Call from the host, an import through the module's re-export of it.
    for (size_t i = 0; i < n_targets; i++)
        failed |= call_target("reexport_", i, &export_types);

    wasm_exporttype_vec_delete(&export_types);
    wasm_extern_vec_delete(&exports);
    wasm_module_delete(module);
    wasm_instance_delete(instance);
    for (size_t i = 0; i < import_types.size; i++)
        wasm_extern_delete(externs[i]);
    free(externs);
    wasm_importtype_vec_delete(&import_types);

    // Shut down.
    printf("Shutting down...\n");
    wasm_store_delete(store);
    wasm_engine_delete(engine);

    if (failed)
        return 1;

    // All done.
    printf("Done.\n");
    return 0;
}
