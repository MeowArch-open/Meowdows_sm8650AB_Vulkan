"""Generate a client-local SPIR-V header from the shader sources."""
import argparse
from pathlib import Path
import struct
import subprocess as sp
import tempfile

root = Path(__file__).resolve().parent
parser = argparse.ArgumentParser(description=__doc__)
parser.add_argument('out', type=Path, help='directory for shaders.h')
args = parser.parse_args()
args.out.mkdir(exist_ok=True, parents=True)
header = ['#pragma once', '#include <stdint.h>', 'namespace shaders {']
with tempfile.TemporaryDirectory() as temp:
    for name, symbol in [('triangle.vert', 'vertex'), ('triangle.frag', 'fragment'),
                         ('alternate.frag', 'alternate'), ('texture.frag', 'texture'), ('scene.vert', 'mesh'), ('scene.frag', 'material'), ('coverage.vert', 'coverageVS'), ('coverage.frag', 'coveragePS'), ('update.comp', 'update')]:
        output = Path(temp) / (name + '.spv')
        sp.run(['glslangValidator', '--quiet', '-V', '--target-env', 'vulkan1.0', '-o', output,
                root / name], check=True)
        sp.run(['spirv-val', '--target-env', 'vulkan1.0', output], check=True)
        words = [f'0x{x:08x}' for x, in struct.iter_unpack('<I', output.read_bytes())]
        header.append('constexpr uint32_t ' + symbol + '[] = {')
        for i in range(0, len(words), 8):
            header.append('    ' + ', '.join(words[i:i + 8]) + ',')
        header.append('};')
header.append('}')
(args.out / 'shaders.h').write_text('\n'.join(header) + '\n', encoding='ascii')
