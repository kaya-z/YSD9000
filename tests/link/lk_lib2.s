; ============================================================
; YSD9000_poc  tests/link/lk_lib2.s
; Version : 0.1.0
; Date    : 2026-10-03
; History :
;   0.1.0  2026-10-03  Initial release.
; ============================================================
        .text
        .global _unused_lib_func
_unused_lib_func:
        call  _does_not_exist   ; this member must not be linked (never referenced)
        ret
