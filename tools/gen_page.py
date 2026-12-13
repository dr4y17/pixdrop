import os, re
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
s = open(os.path.join(root, 'res', 'page.html'), encoding='utf-8').read()
s = '\n'.join(l.strip() for l in s.split('\n') if l.strip())
b = s.encode('utf-8')
out = ['static const char PAGE[] =']
for i in range(0, len(b), 120):
    chunk = b[i:i + 120]
    lit = ''.join('\\x%02x' % c if c < 32 or c > 126 or c in (34, 92, 63) else chr(c) for c in chunk)
    lit = re.sub(r'(\\x[0-9a-f]{2})([0-9a-fA-F])', r'\1""\2', lit)
    out.append('    "' + lit + '"')
out[-1] += ';'
open(os.path.join(root, 'src', 'page.inc'), 'w').write('\n'.join(out) + '\n')
print(len(b), 'bytes')
