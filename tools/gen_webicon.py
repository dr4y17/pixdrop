import io, os
from PIL import Image
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
src = open(os.path.join(root, 'tools', 'gen_icon.py'), encoding='utf-8').read().split('kind, out =')[0]
ns = {}
exec(src, ns)
t = ns['tile']('phone')
out = []
for size, scale in ((180, 5), (192, 5), (512, 14)):
    im = Image.new('RGB', (size, size), ns['BG'][:3])
    s = t.resize((32 * scale, 32 * scale), Image.NEAREST)
    o = (size - 32 * scale) // 2
    im.paste(s, (o, o), s)
    b = io.BytesIO(); im.save(b, 'PNG', optimize=True); d = b.getvalue()
    out.append('static const unsigned char ICON%d[%d] = {%s};' % (size, len(d), ','.join(str(x) for x in d)))
    print(size, len(d), 'bytes')
open(os.path.join(root, 'src', 'webicon.inc'), 'w').write('\n'.join(out) + '\n')
