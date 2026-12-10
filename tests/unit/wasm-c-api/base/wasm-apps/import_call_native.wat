;; Copyright (C) 2026 Intel Corporation.  All rights reserved.
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
;;
;; The same module as import_call.wat without the wasm-c-api imports, for the
;; tests that do not create the instance through wasm-c-api.  The wasm-c-api
;; elements of the table are the local function and are not called.
(module
  (type $t (func (param i32) (result i32)))

  (import "env_native" "f" (func $native (type $t)))
  (import "env_native" "ns" (func $native_ns (type $t)))
  (import "env_native" "str" (func $native_str (type $t)))
  (import "env_raw" "f" (func $raw (type $t)))
  (import "env_raw" "ns" (func $raw_ns (type $t)))
  (import "env_raw" "str" (func $raw_str (type $t)))

  (memory 1)
  (data (i32.const 16) "hello\00")

  (func $local (type $t)
    local.get 0
    i32.const 100
    i32.add)

  (table 10 funcref)
  (elem (i32.const 0) $local $local $local $native $native_ns $native_str
                      $raw $raw_ns $raw_str $local)

  (func (export "direct_local") (type $t) (call $local (local.get 0)))
  (func (export "direct_native") (type $t) (call $native (local.get 0)))
  (func (export "direct_native_ns") (type $t) (call $native_ns (local.get 0)))
  (func (export "direct_native_str") (type $t) (call $native_str (local.get 0)))
  (func (export "direct_raw") (type $t) (call $raw (local.get 0)))
  (func (export "direct_raw_ns") (type $t) (call $raw_ns (local.get 0)))
  (func (export "direct_raw_str") (type $t) (call $raw_str (local.get 0)))

  ;; (argument, element index) -> result
  (func (export "indirect") (param i32 i32) (result i32)
    local.get 0
    local.get 1
    call_indirect (type $t))

  (export "reexport_local" (func $local))
  (export "reexport_native" (func $native))
  (export "reexport_native_ns" (func $native_ns))
  (export "reexport_native_str" (func $native_str))
  (export "reexport_raw" (func $raw))
  (export "reexport_raw_ns" (func $raw_ns))
  (export "reexport_raw_str" (func $raw_str)))
