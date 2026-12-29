"""Build the six optional kernel packs for RTX Ampere, Ada and Blackwell with driver 621.12."""
from fsr_navi2_pass24 import kernel, c, os, Path

def compile_stage(stage, height, sm):
    src = kernel(stage, height)
    os.environ['CUDA_CACHE_DISABLE'] = '1'
    cu = c.WinDLL('nvcuda.dll')
    P = c.c_void_p
    R = c.byref

    def call(name, *a):
        v = getattr(cu, 'cu' + name)(*a)
        if v:
            raise RuntimeError(name, v)
    call('Init', 0)
    ctx = P()
    call('DevicePrimaryCtxRetain', R(ctx), 0)
    call('CtxSetCurrent', ctx)
    link = P()
    out = P()
    size = c.c_size_t()
    call('LinkCreate_v2', 1, (c.c_int * 1)(9), (P * 1)(sm), R(link))
    call('LinkAddData_v2', link, 1, src, c.c_size_t(len(src)), b'test.ptx', 0, None, None)
    call('LinkComplete', link, R(out), R(size))
    image = c.string_at(out, size.value)
    call('LinkDestroy', link)
    call('DevicePrimaryCtxRelease_v2', 0)
    return len(image).to_bytes(4, 'little') + image

if __name__ == "__main__":
    for sm in (86, 89, 120):
        for height in (1080, 2160):
            data = b"".join(compile_stage(i, height, sm) for i in range(4, 27, 2))
            assert data[53] == sm
            suffix = "" if sm == 120 else f"-sm{sm}"
            Path(f"full-{height}{suffix}.bin").write_bytes(data)
