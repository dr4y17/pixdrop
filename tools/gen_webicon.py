import io, os, sys
from PIL import Image
root = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
sys.path.insert(0, os.path.join(root, 'tools'))
import gen_icon
m = gen_icon.master('drop')
out = []
for size in (180, 192, 512):
    im = m.resize((size, size), Image.LANCZOS).convert('RGB')
    b = io.BytesIO(); im.save(b, 'PNG', optimize=True); d = b.getvalue()
    out.append('static const unsigned char ICON%d[%d] = {%s};' % (size, len(d), ','.join(str(x) for x in d)))
    print(size, len(d), 'bytes')
open(os.path.join(root, 'src', 'webicon.inc'), 'w').write('\n'.join(out) + '\n')
