"""兼容 shim：将旧 v2 入口转发到 UMR v3 主编译器。

保留既有符号导出与命令行参数透传，避免现有门禁脚本失效。
"""

from __future__ import annotations

import sys
from pathlib import Path


_SCRIPT_DIR = Path(__file__).resolve().parent
if str(_SCRIPT_DIR) not in sys.path:
    sys.path.insert(0, str(_SCRIPT_DIR))

import gen_modifier_runtime as _runtime  # noqa: E402
from gen_modifier_runtime import (  # noqa: E402,F401
    FILTER_STRUCT,
    FORMAT_VERSION,
    HEADER_STRUCT,
    OPCODE_VALUES,
    OP_STRUCT,
    RECORD_STRUCT,
    RUNTIME_MAGIC,
    STAT_TYPE_NAMES,
    STAT_TYPE_VALUES,
    check_binary_matches,
    compile_from_input,
    compile_runtime_blob,
    load_records,
    parse_args,
    read_json,
    validate_single_stat_percent_mult,
    write_outputs,
)


def main(argv: list[str] | None = None) -> int:
    return _runtime.main(argv)


if __name__ == "__main__":
    raise SystemExit(main())
