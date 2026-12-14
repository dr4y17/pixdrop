import struct
import sys, os, json, socket, hashlib, http.client, urllib.parse, time, threading

host, port, token, recv_dir = sys.argv[1], int(sys.argv[2]), sys.argv[3], (sys.argv[4] if len(sys.argv) > 4 else None)
big = int(sys.argv[5]) if len(sys.argv) > 5 else 0
fails = 0
def check(name, ok, extra=''):
    global fails
    print(('PASS' if ok else 'FAIL') + '  ' + name + (('  ' + extra) if extra else ''))
    fails += not ok

def req(method, path, body=None, headers=None, cookie=True):
    c = http.client.HTTPConnection(host, port, timeout=60)
    h = dict(headers or {})
    if cookie: h['Cookie'] = 'pxd=' + token
    c.request(method, path, body=body, headers=h)
    r = c.getresponse(); data = r.read(); c.close()
    hd = {}
    for k, v in r.getheaders(): hd[k] = hd[k] + ', ' + v if k in hd else v
    return r.status, hd, data

def upload(name, data, b=1, i=0, c=1, t=None):
    q = urllib.parse.urlencode({'n': name, 's': len(data), 'b': b, 'i': i, 'c': c, 't': t if t is not None else len(data)})
    st, h, d = req('POST', '/api/up?' + q, body=data)
    try: j = json.loads(d)
    except Exception: j = {}
    return st, j

st, h, d = req('GET', '/', cookie=False)
check('no cookie -> 403', st == 403, str(st))
st, h, d = req('GET', '/s/WRONGTOKEN', cookie=False)
check('wrong token link -> 403', st == 403, str(st))
st, h, d = req('GET', '/', headers={'Cookie': 'pxd=AAAAAAAAAA'}, cookie=False)
check('wrong cookie -> 403', st == 403, str(st))
st, h, d = req('GET', '/s/' + token, headers={'User-Agent': 'Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)'}, cookie=False)
check('QR link serves page and sets cookie', st == 200 and b'PIXDROP' in d and ('pxd=' + token) in h.get('Set-Cookie', '') and 'SameSite=Lax' in h.get('Set-Cookie', ''), str(st))
check('page tells its language (cookie)', 'pxl=en' in h.get('Set-Cookie', ''), h.get('Set-Cookie', ''))
check('CSP allows name switch', 'pixdrop.local' in h.get('Content-Security-Policy', ''), h.get('Content-Security-Policy', '')[:60])
for sz in (180, 192, 512):
    st2, h2, d2 = req('GET', '/icon-%d.png' % sz, cookie=False)
    check('icon %d public png' % sz, st2 == 200 and d2[:8] == b'\x89PNG\r\n\x1a\n' and h2.get('Content-Type') == 'image/png', '%d %d bytes' % (st2, len(d2)))
st2, h2, d2 = req('GET', '/ping.gif?k=' + token, cookie=False)
check('ping.gif with key', st2 == 200 and d2[:6] == b'GIF89a', str(st2))
st2, h2, d2 = req('GET', '/ping.gif?k=AAAAAAAAAA', cookie=False)
check('ping.gif wrong key -> 403', st2 == 403, str(st2))
st2, h2, d2 = req('GET', '/manifest.json?k=' + token, cookie=False)
mj = json.loads(d2) if st2 == 200 else {}
check('manifest start_url carries key', mj.get('start_url') == '/s/' + token and mj.get('display') == 'standalone', str(mj.get('start_url')))
st2, h2, d2 = req('GET', '/manifest.json', cookie=False)
check('manifest without key -> 403', st2 == 403, str(st2))

def mdns_query(name):
    probe = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); probe.connect(('224.0.0.251', 5353)); myip = probe.getsockname()[0]; probe.close()
    q = struct.pack('>HHHHHH', 0x1234, 0, 1, 0, 0, 0) + b''.join(bytes([len(x)]) + x.encode() for x in name.split('.')) + b'\x00' + struct.pack('>HH', 1, 1)
    u = socket.socket(socket.AF_INET, socket.SOCK_DGRAM); u.settimeout(2)
    u.setsockopt(socket.IPPROTO_IP, socket.IP_MULTICAST_IF, socket.inet_aton(myip))
    u.bind((myip, 0))
    u.sendto(q, ('224.0.0.251', 5353))
    t0 = time.time()
    while time.time() - t0 < 2:
        try: d, src = u.recvfrom(1500)
        except socket.timeout: break
        if len(d) >= 16 and d[:2] == b'\x12\x34' and d[2] & 0x80 and struct.unpack('>H', d[6:8])[0] >= 1:
            return myip, socket.inet_ntoa(d[-4:])
    return myip, None
myip, got = mdns_query('PixDrop.local')
check('mDNS answers pixdrop.local', got == myip, '%s -> %s' % (myip, got))
myip, got = mdns_query('other.local')
check('mDNS ignores other names', got is None, str(got))
st, h, d = req('GET', '/api/state?k=' + token, cookie=False)
check('state with key param, no cookie', st == 200 and b'"pc"' in d, str(st))
st, h, d = req('GET', '/api/state?k=AAAAAAAAAA', cookie=False)
check('wrong key param -> 403', st == 403, str(st))
st, h, d = req('GET', '/f/0?k=' + token, cookie=False)
check('download with key param, no cookie', st in (200, 404, 416), str(st))
st, h, d = req('GET', '/', headers={'User-Agent': 'Mozilla/5.0 (iPhone; CPU iPhone OS 18_0 like Mac OS X)'})
check('page served with cookie', st == 200 and b'PIXDROP' in d and 'text/html' in h.get('Content-Type', ''), '%d bytes' % len(d))
st, h, d = req('GET', '/api/state')
j = json.loads(d)
check('state JSON', st == 200 and 'pc' in j and 'files' in j, 'pc=%s files=%d' % (j.get('pc'), len(j.get('files', []))))

saved = {}
cases = [('photo.jpg', os.urandom(5 * 1024 * 1024 + 123), 'photo.jpg'),
         ('пустой.txt', b'', 'пустой.txt'),
         ('Фото 中文 ✓.png', os.urandom(70000), 'Фото 中文 ✓.png'),
         ('../../evil.txt', b'should land inside', 'evil.txt'),
         ('C:\\Windows\\x.dll', b'nope', 'x.dll'),
         ('CON.txt', b'reserved', '_CON.txt'),
         ('a<b>c:d?.txt', b'chars', 'a_b_c_d_.txt'),
         ('photo.jpg', b'second', 'photo (2).jpg'),
         ('trail. . ', b'dots', 'trail')]
total = sum(len(x[1]) for x in cases)
for i, (n, data, exp) in enumerate(cases):
    st, j = upload(n, data, b=777, i=i, c=len(cases), t=total)
    ok = st == 200 and j.get('ok') == 1 and j.get('name') == exp
    check('upload %r -> %r' % (n, exp), ok, '%d %s' % (st, j))
    saved[exp] = data
if recv_dir:
    time.sleep(0.5)
    for exp, data in saved.items():
        p = os.path.join(recv_dir, exp)
        okf = os.path.exists(p) and hashlib.sha256(open(p, 'rb').read()).digest() == hashlib.sha256(data).digest()
        check('saved bytes match: ' + exp, okf)
    check('nothing escaped receive dir', not os.path.exists(os.path.join(recv_dir, '..', 'evil.txt')) and not os.path.exists(os.path.join(recv_dir, '..', '..', 'evil.txt')))

c = http.client.HTTPConnection(host, port, timeout=30)
c.putrequest('POST', '/api/up?' + urllib.parse.urlencode({'n': 'mismatch.bin', 's': 100, 'b': 9, 'i': 0, 'c': 1, 't': 100}))
c.putheader('Cookie', 'pxd=' + token); c.putheader('Content-Length', '50'); c.endheaders(); c.send(b'x' * 50)
r = c.getresponse(); check('size mismatch rejected', r.status == 400, str(r.status)); c.close()

s = socket.create_connection((host, port), timeout=30)
q = urllib.parse.urlencode({'n': 'aborted.bin', 's': 10_000_000, 'b': 10, 'i': 0, 'c': 1, 't': 10_000_000})
s.sendall(('POST /api/up?%s HTTP/1.1\r\nHost: x\r\nCookie: pxd=%s\r\nContent-Length: 10000000\r\n\r\n' % (q, token)).encode() + os.urandom(3_000_000))
time.sleep(0.5); s.close(); time.sleep(1.5)
if recv_dir:
    left = [f for f in os.listdir(recv_dir) if 'aborted' in f]
    check('aborted upload leaves nothing', not left, str(left))

st, h, d = req('GET', '/api/state'); j = json.loads(d)
check('state tells app language', j.get('lang') == 'en', str(j.get('lang')))
files = j['files']; rev = j['rev']
check('shared files listed', len(files) >= 2, str([f['n'] for f in files]))
for f in files[:2]:
    st, h, d = req('GET', '/f/%d?r=%d' % (f['i'], rev))
    ok = st == 200 and len(d) == f['s'] and 'attachment' in h.get('Content-Disposition', '')
    check('download %s' % f['n'], ok, '%d %d bytes' % (st, len(d)))
    if f['s'] > 100:
        st2, h2, d2 = req('GET', '/f/%d?r=%d' % (f['i'], rev), headers={'Range': 'bytes=10-99'})
        check('range request %s' % f['n'], st2 == 206 and d2 == d[10:100] and h2.get('Content-Range') == 'bytes 10-99/%d' % f['s'], str(st2))
        st3, h3, d3 = req('GET', '/f/%d' % f['i'], headers={'Range': 'bytes=-5'})
        check('suffix range', st3 == 206 and d3 == d[-5:], str(st3))
    if f['n'].endswith('.txt') or 'Привет' in f['n']:
        expected = open(sys.argv[6], 'rb').read() if len(sys.argv) > 6 else None
        if expected is not None: check('download bytes identical', d == expected)
st, h, d = req('GET', '/f/0?r=%d' % (rev + 5))
check('stale list revision -> 409', st == 409, str(st))
st, h, d = req('GET', '/f/999')
check('missing index -> 404', st == 404, str(st))
st, h, d = req('GET', '/f/0', cookie=False)
check('download without cookie -> 403', st == 403, str(st))

res = []
def dl():
    st, h, d = req('GET', '/f/%d' % files[0]['i']); res.append((st, len(d)))
th = [threading.Thread(target=dl) for _ in range(4)]
[t.start() for t in th]; [t.join() for t in th]
check('4 parallel downloads', len(res) == 4 and all(r == (200, files[0]['s']) for r in res), str(res))

if big:
    blob = os.urandom(1 << 20) * big
    t0 = time.time(); st, j = upload('big.bin', blob, b=4242, i=0, c=1)
    dt = time.time() - t0
    check('upload %d MB: %.1f MB/s' % (big, big / dt), st == 200 and j.get('ok') == 1, str(j))
    if recv_dir:
        check('big file size', os.path.getsize(os.path.join(recv_dir, 'big.bin')) == len(blob))

print('FAILED %d' % fails if fails else 'ALL PASSED')
sys.exit(1 if fails else 0)
