# SPDX-License-Identifier: Apache-2.0
"""Embed only the selected test vectors. Run from SW with the RV32 assembler."""
from pathlib import Path
import re
import sys

files = sorted(set(sys.argv[2:]))
out = ['// Generated from the selected test folders.']
rows = []
for i, name in enumerate(files):
    if not re.fullmatch(r'[A-Za-z0-9_][A-Za-z0-9_.-]*', name):
        sys.exit('Invalid test file name: ' + name)
    path = Path('fs') / name
    symbol = 'test_file_%d' % i
    out.append('extern const unsigned char %s[];' % symbol)
    out.append(r'__asm__(".pushsection .rodata.test_files, \"a\"\n.balign 16\n'
               + symbol + r':\n.incbin \"' + str(path) + r'\"\n.popsection\n");')
    rows.append('    {"%s", %s, %d},' % (name, symbol, path.stat().st_size))
out.append('static const struct { const char *name; const unsigned char *data; int len; } test_files[] = {')
out.extend(rows)
out.extend(['    {0, 0, 0}', '};'])
Path(sys.argv[1]).write_text('\n'.join(out) + '\n')
