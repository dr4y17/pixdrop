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
    return r.status, dict(r.getheaders()), data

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
check('QR link sets cookie and redirects', st == 302 and ('pxd=' + token) in h.get('Set-Cookie', '') and 'HttpOnly' in h.get('Set-Cookie', ''), str(st))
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
