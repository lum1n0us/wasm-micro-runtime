;; Copyright (C) 2026 Intel Corporation.  All rights reserved.
;; SPDX-License-Identifier: Apache-2.0 WITH LLVM-exception
;;
;; One local function and one import for each way the host can provide a
;; function, all of the type (i32) -> (i32):
;;
;;   capi        wasm-c-api callback
;;   capi_env    wasm-c-api callback with an env argument
;;   native      native function, registered with a signature "(i)i"
;;   native_ns   native function, registered without a signature
;;   native_str  native function, registered with a signature "($)i": the
;;               runtime converts the string offset into a native pointer
;;   raw, raw_ns, raw_str   the same three, registered as raw natives
;;
;; Each of them gives a different result, so a result shows which function ran.
;; An import named `multi` returns two results.
;;
;; The module reaches the functions in these ways:
;;  - direct_<name>   a direct call
;;  - indirect        call_indirect through a table, the element index is the
;;                    second parameter; the table order is the one of the list
;;                    above, with `multi` as the last element
;;  - reexport_<name> a re-export, the only way the host reaches an import
;;
;; The string "hello" sits at offset 16.
(module
  (type $t (func (param i32) (result i32)))
  (type $multi (func (param i32) (result i32 i32)))

  (import "env_capi" "f" (func $capi (type $t)))
  (import "env_capi" "f_env" (func $capi_env (type $t)))
  (import "env_native" "f" (func $native (type $t)))
  (import "env_native" "ns" (func $native_ns (type $t)))
  (import "env_native" "str" (func $native_str (type $t)))
  (import "env_raw" "f" (func $raw (type $t)))
  (import "env_raw" "ns" (func $raw_ns (type $t)))
  (import "env_raw" "str" (func $raw_str (type $t)))
  (import "env_capi" "multi" (func $multi (type $multi)))

  (memory 1)
  (data (i32.const 16) "hello\00")

  (func $local (type $t)
    local.get 0
    i32.const 100
    i32.add)

  (table 10 funcref)
  (elem (i32.const 0) $local $capi $capi_env $native $native_ns $native_str
                      $raw $raw_ns $raw_str $multi)

  (func (export "direct_local") (type $t) (call $local (local.get 0)))
  (func (export "direct_capi") (type $t) (call $capi (local.get 0)))
  (func (export "direct_capi_env") (type $t) (call $capi_env (local.get 0)))
  (func (export "direct_native") (type $t) (call $native (local.get 0)))
  (func (export "direct_native_ns") (type $t) (call $native_ns (local.get 0)))
  (func (export "direct_native_str") (type $t) (call $native_str (local.get 0)))
  (func (export "direct_raw") (type $t) (call $raw (local.get 0)))
  (func (export "direct_raw_ns") (type $t) (call $raw_ns (local.get 0)))
  (func (export "direct_raw_str") (type $t) (call $raw_str (local.get 0)))
  (func (export "direct_multi") (type $multi) (call $multi (local.get 0)))

  ;; (argument, element index) -> result
  (func (export "indirect") (param i32 i32) (result i32)
    local.get 0
    local.get 1
    call_indirect (type $t))

  (func (export "indirect_multi") (param i32) (result i32 i32)
    local.get 0
    i32.const 9
    call_indirect (type $multi))

  (export "reexport_local" (func $local))
  (export "reexport_capi" (func $capi))
  (export "reexport_capi_env" (func $capi_env))
  (export "reexport_native" (func $native))
  (export "reexport_native_ns" (func $native_ns))
  (export "reexport_native_str" (func $native_str))
  (export "reexport_raw" (func $raw))
  (export "reexport_raw_ns" (func $raw_ns))
  (export "reexport_raw_str" (func $raw_str))
  (export "reexport_multi" (func $multi)))
