"""WIP offline RTX test for the pinned 4.1.2 Navi2 1080p and 2160p Quality INT8 dispatches.

Run with Python -B and the local snapshot directory. No SDK data is distributed.
The launch uses blocks of 128 threads. One warp handles 16 adjacent
pixels of a fixed grid. Only the two captured shapes are supported.
"""
import argparse
import ctypes as c
import hashlib
import os
from pathlib import Path


SHADERS = {
    20: '0ab6c0042d1166bc28ab84996fe33113e29d4a17025148c21465c2b69021079f',
    16: '09f582f411fdc76c65d1fb10478848fb96a40a35e4b9542d085a870ce5d9ee8c',
    18: 'a39d11d015c38c7aa05a561b24409d0c79d57bdb5009a3e138532b75a8f8221f',
    8: '10f9e8fe79ff3002d37922d9c64f45286ee7a516f7c00091a2d55e9cc9d67d8f',
    14: '8e896a474c1fd88a0a2482df7ea23ff850c2877c64e0594046d87bc27921b91d',
    10: '6b4bb75c684e491d0d3efbfbeb0da1c4297c8e929572736e55f1409d68f6066e',
    12: '5a1e0c0a1c27f31fc6456e2a778e2644bf43df80473bbb28ac85b5072d6c72c0',
    22: 'a9739ce86897363999265c8eea2e3cdb9bbacb267d21ba70ed2105d19ab88535',
    4: '6a1c148a62d51b669afd105a8dbdc1d09fe642bbbc556b0b504eac84814be148',
    6: '0dd660cabedc2e40d6fd541d021756f68e34e2f3bdd8ef4547a13b880d77f55d',
    24: '636fbe361ae302c56d5d1b567caf8aff7edc2870cba45c6ea0f54ca1fc9822f7',
    26: 'cb8dfb71f2039976a4c773726e576b2b897e772930067afe2efa667667203c37',
}

RESIDUAL = (4, 6, 26)
DEEP = (14, 16, 18, 20)


def grid(stage, height):
    if stage not in SHADERS or height not in (1080, 2160):
        raise ValueError((stage, height))
    divisor = 2 if stage in RESIDUAL else 8 if stage in DEEP else 4
    return height * 16 // 9 // divisor, height // divisor


def kernel(stage=24, height=2160):
    width, rows = grid(stage, height)
    full, mid, deep = (height * 16 // 9 // n for n in (2, 4, 8))
    # NHWC16 planes have a one-pixel halo on every side.
    p0, p1, p2 = ((w + 2) * 16 for w in (full, mid, deep))
    a1 = p0 * (height // 2 + 2)
    plane1 = p1 * (height // 4 + 2)
    plane2 = p2 * (height // 8 + 2)
    a2 = a1 + 2 * plane1
    a3 = a2 + 4 * plane2

    # Initializer bias, input plane, output plane and three requantization shifts.
    residual = {
        4: (3456, 0, a1, 7, 8, 6),
        6: (7168, a1, 0, 8, 7, 7),
        26: (125312, a2, 0, 7, 8, 7),
    }

    # Spatial bias, scratch planes, quantization shifts and per-plane skip multipliers.
    wide = {
        10: (13056, a1, a2, 7, 8, (8, 9), (256, 256)),
        12: (19968, a2, a1, 8, 8, (8, 8), (128, 256)),
        22: (109312, a3, a1, 8, 7, (7, 7), (128, 128)),
    }

    # Input channels, bias, source, target, input pitch, output pitch, output plane stride.
    down = {
        8: (16, 10624, 0, a1, p0, p1, plane1),
        14: (32, 32768, a1, a2, p1, p2, plane2),
    }

    code = ['''.version 8.0
.target sm_80
.address_size 64
.visible .entry test(.param .u64 X, .param .u64 W){
.reg .b64 x,w,bp,wp,ip,op,off;
.reg .b32 a<16>, b<16>, c<32>, h<16>, f<16>,t,u,v,j,l,r,i,o,dx,dy,g,z,temp,k,j2;
.reg .pred p;
ld.param.u64 x,[X];ld.param.u64 w,[W];
mov.u32 i,%ctaid.x;mov.u32 l,%tid.x;mad.lo.u32 i,i,128,l;
shr.u32 r,i,5;div.u32 dy,r,60;rem.u32 dx,r,60;
and.b32 l,l,31;shr.u32 g,l,2;mad.lo.u32 dx,dx,16,g;
and.b32 j,l,3;shl.b32 z,j,2;
shl.b32 o,dx,4;mad.lo.u32 o,dy,15392,o;
add.u32 k,o,z;cvt.u64.u32 off,k;add.u64 ip,x,off;
mad.lo.u32 k,j,2,o;cvt.u64.u32 off,k;add.u64 op,x,off;
shl.b32 k,j,3;cvt.u64.u32 off,k;add.u64 bp,w,off;
and.b32 t,l,28;and.b32 u,l,1;shl.b32 u,u,1;add.u32 t,t,u;
setp.lt.u32 p,j,2;
''']

    code[0] = code[0].replace('r,60;', f'r,{width // 16};').replace('15392', str((width + 2) * 16))
    if stage in (16, 18, 20):
        code[0] = code[0].replace('c<32>', 'c<64>')
    # 240 x 135 ends in one live warp. Exit whole warps before collective ops.
    if width * rows % 64:
        code.append(f'setp.ge.u32 p,r,{width * rows // 16};@p ret;setp.lt.u32 p,j,2;')

    def e(s):
        code.append(s + ';')

    def regs(q, n, start=0):
        return '{' + ','.join((f'{q}{i + start}' for i in range(n))) + '}'

    def begin(n, bias, K):
        e(f'mad.lo.u32 k,g,{K},z')
        e('cvt.u64.u32 off,k')
        e('add.u64 wp,w,off')
        for i in range(n // 8):
            e(f'ld.global.v2.u32 {{c{i * 4},c{i * 4 + 1}}},[bp+{bias + 32 * i}]')
            for a in range(2):
                e(f'mov.b32 c{i * 4 + 2 + a},c{i * 4 + a}')

    def mma(n, addr, K, start=0, chunk=32):
        for i in range(n // 8):
            for b in range(chunk // 16):
                e(f'ld.global.u32 b{b},[wp+{addr + i * 8 * K + b * 16}]')
            out = regs('c', 4, i * 4)
            e(f'mma.sync.aligned.m16n8k{chunk}.row.col.s32.s8.s8.s32 ' + out + ',' + regs('a', chunk // 8, start) + ',' + regs('b', chunk // 16) + ',' + out)

    def scale(n, shift, relu=False, skip=None, residual_scale=None):
        # Add half minus one plus quotient parity for nearest-even rounding.
        for i in range(n // 2):
            x = f'c{i}'
            if skip:
                if not i % 2:
                    e(f'ld.global.s16 f3,[op+{skip(i)}]')
                e(f'bfe.s32 f4,f3,{8 * (i % 2)},8')
                e(f'mad.lo.s32 {x},f4,{(residual_scale or (256 if shift == 9 else 128))},{x}')
            e(f'shr.u32 f0,{x},{shift}')
            e('and.b32 f0,f0,1')
            e(f'add.s32 {x},{x},{(1 << (shift - 1)) - 1}')
            e(f'add.s32 {x},{x},f0')
            e(f'shr.s32 {x},{x},{shift}')
            if relu:
                e(f'max.s32 {x},{x},0')

    def pack(n):
        # Saturate both channel pairs in each lane before gathering neighbors.
        e('selp.b32 temp,0x5410,0x7632,p')
        e('add.u32 j2,t,1')
        for i in range(n // 16):
            for row in range(2):
                k = i * 8 + row * 2
                e(f'cvt.pack.sat.s8.s32.b32 f0,c{k + 5},c{k + 4},0')
                e(f'cvt.pack.sat.s8.s32.b32 f0,c{k + 1},c{k},f0')
                e('shfl.sync.idx.b32 u,f0,t,31,0xffffffff')
                e('shfl.sync.idx.b32 v,f0,j2,31,0xffffffff')
                e(f'prmt.b32 a{i * 2 + row},u,v,temp')

    if stage in RESIDUAL:
        bias, source, target, spatial_shift, expand_shift, final_shift = residual[stage]
        begin(16, bias, 16)
        for tap in range(9):
            for row in range(2):
                offset = source + tap // 3 * p0 + tap % 3 * 16 + row * 128
                e(f'ld.global.u32 a{row},[ip+{offset}]')
            mma(16, bias - 2304 + tap * 256, 16, chunk=16)
        scale(16, spatial_shift)
        pack(16)
        begin(32, bias + 640, 16)
        mma(32, bias + 128, 16, chunk=16)
        scale(32, expand_shift, True)
        pack(32)
        begin(16, bias + 1280, 32)
        mma(16, bias + 768, 32)

        # 16 bytes per pixel, one border pixel on each side.
        def center(i):
            return p0 + 16 + i // 4 * 8 + i // 2 % 2 * 128

        scale(16, final_shift, skip=lambda i: source + center(i), residual_scale=64)
        for i in range(0, 8, 2):
            e(f'cvt.pack.sat.s8.s32.b32 f0,c{i + 1},c{i},0')
            e(f'st.global.u16 [op+{target + center(i)}],f0')
    elif stage in down:
        channels, bias, source, target, pitch, out_pitch, plane_stride = down[stage]
        outputs = channels * 2
        begin(outputs, bias, channels)
        # One warp reads four taps for each of sixteen output positions.
        e('shl.b32 k,dx,5')
        e(f'mad.lo.u32 k,dy,{pitch * 2},k')
        e('add.u32 k,k,z')
        e('cvt.u64.u32 off,k')
        e('add.u64 ip,x,off')
        for tap in range(4):
            for plane in range(channels // 16):
                offset = source + plane * plane1 + (1 + tap // 2) * pitch + (1 + tap % 2) * 16
                for row in range(2):
                    e(f'ld.global.u32 a{plane * 2 + row},[ip+{offset + row * 256}]')
            mma(outputs, bias - (4 - tap) * outputs * channels, channels, chunk=channels)
        scale(outputs, 7 if stage == 8 else 8)
        pack(outputs)
        e('add.u64 op,x,0')
        e('mad.lo.u32 k,dy,' + str(out_pitch) + ',z')
        e('mad.lo.u32 k,dx,16,k')
        e('cvt.u64.u32 off,k')
        e('add.u64 op,x,off')
        for i in range(outputs // 8):
            addr = target + out_pitch + 16 + i // 2 * plane_stride + i % 2 * 128
            e(f'st.global.u32 [op+{addr}],a{i}')
    elif stage in (16, 18, 20):
        # Grouped spatial convolution on the first two planes.
        bias, source, target, spatial, expand = (
            (37632, a2, a3, 7, 7) if stage == 16 else
            (59520, a3, a2, 9, 6) if stage == 18 else
            (81408, a2, 0, 8, 7))
        for plane in range(2):
            begin(16, bias + 64 * plane, 16)
            for tap in range(9):
                for row in range(2):
                    offset = source + plane * plane2 + tap // 3 * p2 + tap % 3 * 16 + row * 128
                    e(f'ld.global.u32 a{row},[ip+{offset}]')
                mma(16, bias - 4608 + tap * 512 + plane * 256, 16, chunk=16)
            scale(16, spatial)
            pack(16)
            for row in range(2):
                e(f'mov.b32 h{2 * plane + row},a{row}')
        for i in range(4):
            e(f'mov.b32 a{i},h{i}')
            e(f'ld.global.u32 a{i + 4},[ip+{source + (2 + i // 2) * plane2 + p2 + 16 + i % 2 * 128}]')
        begin(128, bias + 8320, 64)
        for k in range(2):
            mma(128, bias + 128 + k * 32, 64, k * 4)
        scale(128, expand, True)
        pack(128)
        if stage == 20:
            begin(64, 98432, 128)
            for k in range(4):
                mma(64, 90240 + k * 32, 128, k * 4)
            scale(64, 7, skip=lambda i: source + p2 + 16 + i // 8 * plane2 + i // 4 % 2 * 8 + i // 2 % 2 * 128)
            pack(64)
            e('shl.b32 k,o,1')
            e(f'mad.lo.u32 k,dy,{mid * 16},k')
            e('mad.lo.u32 k,j,2,k')
            e('cvt.u64.u32 off,k')
            e('add.u64 op,x,off')
            for phase in range(4):
                begin(32, 106880, 64)
                for k in range(2):
                    mma(32, 98688 + phase * 2048 + k * 32, 64, k * 4)
                base = p1 + 16 + phase // 2 * p1 + phase % 2 * 16
                addr = lambda i: base + i // 8 * plane1 + i // 4 % 2 * 8 + i // 2 % 2 * 256
                scale(32, 9, skip=lambda i: a1 + addr(i))
                for i in range(0, 16, 2):
                    e(f'cvt.pack.sat.s8.s32.b32 f0,c{i + 1},c{i},0')
                    e(f'st.global.u16 [op+{a3 + addr(i)}],f0')
        else:
            for plane in range(4):
                begin(16, bias + 17024 + plane * 64, 128)
                for k in range(4):
                    mma(16, bias + 8832 + plane * 2048 + k * 32, 128, k * 4)

                def center(i):
                    return p2 + 16 + plane * plane2 + i // 4 * 8 + i // 2 % 2 * 128

                shift = 7 if stage == 16 and plane < 2 else 8
                multiplier = 128 if stage == 16 or plane < 2 else 256
                scale(16, shift, skip=lambda i: source + center(i), residual_scale=multiplier)
                for i in range(0, 8, 2):
                    e(f'cvt.pack.sat.s8.s32.b32 f0,c{i + 1},c{i},0')
                    e(f'st.global.u16 [op+{target + center(i)}],f0')
    elif stage in wide:
        bias, source, target, spatial_shift, expand_shift, shifts, multipliers = wide[stage]
        begin(16, bias, 16)
        for tap in range(9):
            for row in range(2):
                offset = source + tap // 3 * p1 + tap % 3 * 16 + row * 128
                e(f'ld.global.u32 a{row},[ip+{offset}]')
            mma(16, bias - 2304 + tap * 256, 16, chunk=16)
        scale(16, spatial_shift)
        pack(16)
        for row in range(2):
            e(f'ld.global.u32 a{row + 2},[ip+{source + plane1 + p1 + 16 + row * 128}]')
        begin(64, bias + 2176, 32)
        mma(64, bias + 128, 32)
        scale(64, expand_shift, True)
        pack(64)
        for plane in range(2):
            begin(16, bias + 4480 + plane * 64, 64)
            weights = bias + 2432 + plane * 1024
            mma(16, weights, 64)
            mma(16, weights + 32, 64, 4)

            def center(i):
                return p1 + 16 + plane * plane1 + i // 4 * 8 + i // 2 % 2 * 128

            scale(16, shifts[plane], skip=lambda i: source + center(i), residual_scale=multipliers[plane])
            for i in range(0, 8, 2):
                e(f'cvt.pack.sat.s8.s32.b32 f0,c{i + 1},c{i},0')
                e(f'st.global.u16 [op+{target + center(i)}],f0')
    else:
        # Partial 3x3 convolution. The SDK zeroed the one-pixel halo.
        begin(16, 116224, 16)
        for tap in range(9):
            for row in range(2):
                e(f'ld.global.u32 a{row},[ip+{a1 + tap // 3 * p1 + tap % 3 * 16 + row * 128}]')
            mma(16, 113920 + tap * 256, 16, chunk=16)
        scale(16, 8)
        pack(16)
        for row in range(2):
            e(f'ld.global.u32 a{row + 2},[ip+{a1 + plane1 + p1 + 16 + row * 128}]')

        # Concatenate the unfiltered plane and expand 32 -> 64.
        begin(64, 118400, 32)
        mma(64, 116352, 32)
        scale(64, 8, True)
        pack(64)

        # Contract to 32 channels and add both residual planes.
        begin(32, 120704, 64)
        mma(32, 118656, 64)
        mma(32, 118688, 64, 4)
        scale(32, 9, skip=lambda i: a1 + p1 + 16 + i // 8 * plane1 + i // 4 % 2 * 8 + i // 2 % 2 * 128)
        pack(32)

        # Four subpixels per input. The output has its own padded pitch.
        for phase in range(4):
            begin(16, 122880, 32)
            mma(16, 120832 + phase * 512, 32)
            base = p0 + 16 + phase // 2 * p0 + phase % 2 * 16
            e('shl.b32 k,o,1')
            e(f'mad.lo.u32 k,dy,{full * 16},k')
            e('mad.lo.u32 k,j,2,k')
            e('cvt.u64.u32 off,k')
            e('add.u64 op,x,off')
            addr = lambda i: base + i // 4 * 8 + i // 2 % 2 * 256
            scale(16, 7, skip=addr)
            for i in range(0, 8, 2):
                e(f'cvt.pack.sat.s8.s32.b32 f0,c{i + 1},c{i},0')
                e(f'st.global.u16 [op+{a2 + addr(i)}],f0')
    src = ('\n'.join(code) + '\nret;\n}').encode() + b'\x00'
    return src


def verify(d, stage=24, export=False, height=2160):
    def checked(name, length):
        data = (d / name).read_bytes()
        if len(data) != length:
            raise ValueError(name)
        return data

    width, rows = grid(stage, height)
    if height == 1080:
        prefix, base = 'small12', (stage // 2 - 2) * 3
    else:
        if hashlib.sha256((d / f'nav{stage}.dxbc').read_bytes()).hexdigest() != SHADERS[stage]:
            raise ValueError('Unexpected shader')
        base = {20: 6, 16: 0, 18: 3, 4: 0, 6: 3, 8: 0, 14: 3, 10: 0, 12: 3, 22: 6, 24: 0, 26: 6}[stage]
        prefix = 'deep16' if stage in (16, 18, 20) else 'snap24' if stage == 24 else 'wide' if stage in (10, 12, 22) else 'down' if stage in (8, 14) else 'residual'
    w = checked(f'{prefix}-{base}.bin', 131072)
    if height == 1080 and hashlib.sha256(w).hexdigest() != (
            'a54e552ff69a3f7199861417f7ae461d1f67f636ab532c6ec9d8ea5d2963735a'):
        raise ValueError('Unexpected 1080p initializer')
    x = checked(f'{prefix}-{base+1}.bin', 20880256 if height == 1080 else 83232256)
    y = checked(f'{prefix}-{base+2}.bin', len(x))
    if x == y:
        raise ValueError('Unchanged reference')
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
    call('LinkCreate_v2', 0, None, None, R(link))
    call('LinkAddData_v2', link, 1, src, c.c_size_t(len(src)), b'test.ptx', 0, None, None)
    call('LinkComplete', link, R(out), R(size))
    mod = P()
    fn = P()
    call('ModuleLoadData', R(mod), c.string_at(out, size.value))
    call('ModuleGetFunction', R(fn), mod, b'test')

    def buf(b):
        a = P()
        call('MemAlloc_v2', R(a), c.c_size_t(len(b)))
        call('MemcpyHtoD_v2', a, b, c.c_size_t(len(b)))
        return a
    X = buf(x)
    W = buf(w)
    args = (P * 2)(c.addressof(X), c.addressof(W))
    call('LaunchKernel', fn, (width * rows + 63) // 64, 1, 1, 128, 1, 1, 0, None, args, None)
    o = c.create_string_buffer(len(y))
    call('MemcpyDtoH_v2', o, X, c.c_size_t(len(y)))
    v = o.raw
    if v != y:
        raise RuntimeError('Scratch mismatch')
    if export:
        # Keep the JIT image local and only export a byte-verified kernel.
        name = f'small{stage}.cubin' if height == 1080 else f'pass{stage}.cubin'
        with (d / name).open('xb') as f:
            f.write(c.string_at(out, size.value))
    print('PASS', stage, len(v), 'bytes', hashlib.sha256(src[:-1]).hexdigest())


if __name__ == '__main__':
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('directory', type=Path)
    parser.add_argument('stage', type=int, choices=sorted(SHADERS), nargs='?', default=24)
    parser.add_argument('--export', action='store_true', help='Create passN.cubin beside the snapshots')
    parser.add_argument('--height', type=int, choices=(1080, 2160), default=2160)
    args = parser.parse_args()
    verify(args.directory, args.stage, args.export, args.height)
