#!/usr/bin/env python3
"""Verificacion estatica de compatibilidad con Windows 7 SP1 (x86/x64).

Revisa un PE y falla (RC=1) si:
  - machine no coincide con --expect (x86=0x14C, x64=0x8664)
  - subsystem no es GUI (2)
  - version de OS del PE > 6.1 (Windows 8+)
  - importa funciones Win8+ no permitidas: GetSystemTimePreciseAsFileTime,
    WaitOnAddress, WakeByAddressAll/Single, SetProcessDpiAwarenessContext,
    GetCurrentPackageId

Advertencia (NO falla) si importa api-ms-win-crt-* (UCRT: necesita KB2999226
en Windows 7 sin service pack actualizado). Es la misma policy que usa el
build de referencia: UCRT es warning-only.

Uso:
    check_pe.py <exe> --expect x86
    check_pe.py <exe> --expect x64
"""
import sys
import struct

BAD_FUNCS = {
    "GetSystemTimePreciseAsFileTime",
    "WaitOnAddress",
    "WakeByAddressAll",
    "WakeByAddressSingle",
    "SetProcessDpiAwarenessContext",
    "GetCurrentPackageId",
}


def _rva2off(sections, rva):
    for _name, vs, va, rs, pr in sections:
        if va <= rva < va + max(vs, rs):
            return pr + (rva - va)
    return None


def parse_pe(data):
    if data[:2] != b"MZ":
        raise ValueError("no es un PE (MZ)")
    pe_off = struct.unpack_from("<I", data, 0x3C)[0]
    if data[pe_off:pe_off + 4] != b"PE\0\0":
        raise ValueError("no es un PE")
    coff = pe_off + 4
    machine, nsec, _ts, _ptr, _nsym, opt_size, _attrs = struct.unpack_from(
        "<HHIIIHH", data, coff
    )
    opt = coff + 20
    magic = struct.unpack_from("<H", data, opt)[0]
    is64 = magic == 0x20B
    major_os = struct.unpack_from("<H", data, opt + 40)[0]
    minor_os = struct.unpack_from("<H", data, opt + 42)[0]
    subsys = struct.unpack_from("<H", data, opt + 68)[0]

    sec_off = opt + opt_size
    sections = []
    for i in range(nsec):
        o = sec_off + i * 40
        name = data[o:o + 8].rstrip(b"\0").decode("latin1")
        vs, va, rs, pr = struct.unpack_from("<IIII", data, o + 8)
        sections.append((name, vs, va, rs, pr))

    # Data directory index 1 = Import Directory
    dd_off = opt + 96
    imp_rva, _imp_size = struct.unpack_from("<II", data, dd_off + 8)

    imports = {}
    if imp_rva:
        o = _rva2off(sections, imp_rva)
        while o and data[o:o + 8] != b"\0" * 8:
            ilt_rva, _ts2, _fwd, name_rva, iat_rva = struct.unpack_from(
                "<IIIII", data, o
            )
            no = _rva2off(sections, name_rva)
            dll = data[no:data.index(b"\0", no)].decode("latin1") if no else "?"
            funcs = []
            tbl = ilt_rva or iat_rva
            if tbl:
                to = _rva2off(sections, tbl)
                step = 8 if is64 else 4
                while to:
                    ent = struct.unpack_from("<Q" if is64 else "<I", data, to)[0]
                    to += step
                    if ent == 0:
                        break
                    if ent & (0x8000000000000000 if is64 else 0x80000000):
                        funcs.append("@%d" % (ent & 0xFFFF))
                    else:
                        fo = _rva2off(sections, ent & 0x7FFFFFFF)
                        if fo:
                            nm = data[fo + 2:data.index(b"\0", fo + 2)].decode("latin1")
                            funcs.append(nm)
            imports[dll] = funcs
            o += 20
    return machine, subsys, (major_os, minor_os), is64, imports


def main():
    if len(sys.argv) != 4 or sys.argv[2] != "--expect":
        print("uso: check_pe.py <exe> --expect x86|x64")
        sys.exit(2)
    path, expect = sys.argv[1], sys.argv[3]
    if expect not in ("x86", "x64"):
        print("expect debe ser x86 o x64")
        sys.exit(2)

    data = open(path, "rb").read()
    machine, subsys, (mo, no), is64, imports = parse_pe(data)
    exp_machine = 0x14C if expect == "x86" else 0x8664

    print("machine=0x%04x subsystem=%d os_ver=%d.%d is64=%s"
          % (machine, subsys, mo, no, is64))

    fails = []
    if machine != exp_machine:
        fails.append("machine=0x%04x (esperado 0x%04x)" % (machine, exp_machine))
    if subsys != 2:
        fails.append("subsystem=%d (esperado 2=GUI)" % subsys)
    if mo > 6 or (mo == 6 and no > 1):
        fails.append("os_ver=%d.%d (max 6.1 = Windows 7)" % (mo, no))

    ucrt = False
    for dll, funcs in imports.items():
        if dll.startswith("api-ms-win-crt-"):
            ucrt = True
            continue
        for f in funcs:
            if f in BAD_FUNCS:
                fails.append("%s importa %s (Win8+)" % (dll, f))

    if ucrt:
        print("ADVERTENCIA: importa UCRT api-ms-win-crt-* (necesita KB2999226 en Win7)")

    if fails:
        print("RESULT: FAIL")
        for x in fails:
            print("  -", x)
        sys.exit(1)
    print("RESULT: OK")
    sys.exit(0)


if __name__ == "__main__":
    main()
