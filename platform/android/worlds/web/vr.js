// MONOLITH for Android: the visuals on the full screen, or split for a Cardboard headset.
// orientation sensor -> two eye views -> lens (barrel) correction.
const $ = id => document.getElementById(id);
const msg = t => { $('msg').textContent = t; };
let T;
try { T = await import('./three.module.min.js'); }
catch (e) { msg('The 3D engine did not load. Reinstall the app.'); throw e; }
T.ColorManagement.enabled = false; // every shader here writes display colours directly

/* ---------- settings ---------- */
const SLIDERS = [ // key, label, min, max, step, default, unit
  ['sep', 'Eye distance', 40, 72, 1, 62, ' mm'],
  ['size', 'View size', 36, 70, 1, 60, ' mm'],
  ['curve', 'Lens curve', 0, 2, .05, 1, ''],
  ['depth', '3D depth', 0, 2, .05, 1, ''],
  ['shift', 'Center', -12, 12, .5, 0, ' mm'],
];
const S = {};
const PPM = +new URLSearchParams(location.search).get('ppm') || 6.3; // css px per mm, measured by the app
let flat = true; // full screen or Cardboard
SLIDERS.forEach(s => S[s[0]] = s[5]);
try { Object.assign(S, JSON.parse(localStorage.getItem('monolith-vr') || '{}')); } catch {}
const save = () => { try { localStorage.setItem('monolith-vr', JSON.stringify(S)); } catch {} };
function drawSettings() {
  $('set').innerHTML = SLIDERS.map(([k, n, a, b, st, , u]) =>
    `<label for="s-${k}">${n}<input id="s-${k}" type="range" min="${a}" max="${b}" step="${st}"><output id="o-${k}"></output></label>`).join('') +
    '<div class="row"><button id="flat"></button><button id="reset">Reset</button><button id="center">Recenter</button><button id="done">Done</button></div>';
  const show = () => {
    SLIDERS.forEach(([k, , , , , , u]) => { $('s-' + k).value = S[k]; $('o-' + k).textContent = S[k] + u; });
    $('flat').textContent = flat ? 'Cardboard' : 'Full screen';
  };
  SLIDERS.forEach(([k]) => $('s-' + k).oninput = e => { S[k] = +e.target.value; show(); save(); });
  $('flat').onclick = () => { $('set').hidden = true; setMode(!flat); };
  $('reset').onclick = () => { SLIDERS.forEach(s => S[s[0]] = s[5]); show(); save(); };
  $('center').onclick = () => recenter();
  $('done').onclick = () => { $('set').hidden = true; if (!lensTry) return; lensTry = false; exitVR(); };
  show(); drawSettings.show = show;
}

/* ---------- renderer and shared shader code ---------- */
const canvas = $('c');
const gl = new T.WebGLRenderer({ canvas, antialias: false, powerPreference: 'high-performance' });
gl.outputColorSpace = T.LinearSRGBColorSpace;
gl.autoClear = false;
const touch = matchMedia('(pointer:coarse)').matches;
const EYE = touch ? 1024 : 900;
const rt = new T.WebGLRenderTarget(EYE * 2, EYE, { samples: 4 });
const heat = new T.WebGLRenderTarget(768, 384, { wrapS: T.RepeatWrapping, depthBuffer: false });

const U = { t: { value: 0 }, bass: { value: 0 }, high: { value: 0 }, beat: { value: 0 }, heat: { value: heat.texture } };
const mat = (vs, fs, u = {}, o = {}) => new T.ShaderMaterial({ vertexShader: LIB + vs, fragmentShader: LIB + fs, uniforms: { ...U, ...u }, ...o });
const LIB = `
uniform float t,bass,high,beat; uniform sampler2D heat;
float h1(float n){return fract(sin(n*91.345)*4375.85);}
float h3(vec3 p){p=fract(p*.3183+.1);p*=17.;return fract(p.x*p.y*p.z*(p.x+p.y+p.z));}
float ns(vec3 x){vec3 i=floor(x),f=fract(x);f=f*f*(3.-2.*f);
 return mix(mix(mix(h3(i),h3(i+vec3(1,0,0)),f.x),mix(h3(i+vec3(0,1,0)),h3(i+vec3(1,1,0)),f.x),f.y),
 mix(mix(h3(i+vec3(0,0,1)),h3(i+vec3(1,0,1)),f.x),mix(h3(i+vec3(0,1,1)),h3(i+1.),f.x),f.y),f.z);}
float fbm(vec3 p){return ns(p)*.5+ns(p*2.03+7.)*.27+ns(p*4.1+3.)*.15+ns(p*8.3)*.08;}
vec3 burn(float v){v=clamp(v,0.,1.);
 vec3 c=mix(vec3(.015,.01,.03),vec3(.24,.06,.38),smoothstep(.12,.36,v));
 c=mix(c,vec3(.82,.1,.26),smoothstep(.34,.52,v));c=mix(c,vec3(1.,.36,.06),smoothstep(.5,.66,v));
 c=mix(c,vec3(1.,.8,.22),smoothstep(.66,.82,v));return mix(c,vec3(1.,.96,.88),smoothstep(.84,1.,v));}
vec3 sky(vec3 d){d=normalize(d);return texture2D(heat,vec2(atan(d.x,-d.z)/6.2831853+.5,asin(clamp(d.y,-1.,1.))/3.1415927+.5)).rgb;}
`;

/* the burned-thermal image: painted once per frame on a 360 map, used by all worlds */
const quad = new T.Mesh(new T.PlaneGeometry(2, 2));
quad.frustumCulled = false;
const flatCam = new T.Camera();
const heatMat = mat('varying vec2 v;void main(){v=uv;gl_Position=vec4(position.xy,0,1);}', `varying vec2 v;
void main(){float a=(v.x-.5)*6.2831853,b=(v.y-.5)*3.1415927;vec3 d=vec3(sin(a)*cos(b),sin(b),-cos(a)*cos(b));
 float T=t*.07;vec3 w=vec3(fbm(d*1.7+T),fbm(d*1.7+vec3(5.2,1.3,T)),fbm(d*1.7+vec3(T,9.1,2.8)));
 vec3 q=d*vec3(1.5,.75,1.5)+w*(2.1+bass*.35);float n=fbm(q+vec3(0,-T*1.6,0));
 float beam=pow(1.-abs(ns(q*1.35+4.)*2.-1.),7.);float veil=fbm(d*3.1+w.zxy*2.4);
 float val=smoothstep(.26,.78,n)*.72+beam*(.42+bass*.4)*smoothstep(.3,.6,n)+(veil-.5)*.32;
 vec3 c=burn(val);c=mix(c,vec3(.5,.42,.8)*(.35+val),smoothstep(.56,.74,w.y)*.55);
 gl_FragColor=vec4(c,1);}`, {}, { depthTest: false, depthWrite: false });
delete heatMat.uniforms.heat; // it cannot read the texture it is painting

/* ---------- worlds ---------- */
const scene = new T.Scene();
const VSN = 'varying vec3 w,n;varying vec2 v;';
const inst = (geo, n, attrs, m) => {
  const g = new T.InstancedBufferGeometry().copy(geo); g.instanceCount = n;
  for (const [k, size, f] of attrs) {
    const a = new Float32Array(n * size);
    for (let i = 0; i < n; i++) [].concat(f(i)).forEach((x, j) => a[i * size + j] = x);
    g.setAttribute(k, new T.InstancedBufferAttribute(a, size));
  }
  const mesh = new T.Mesh(g, m); mesh.frustumCulled = false; return mesh;
};
const dome = (fs, u) => new T.Mesh(new T.SphereGeometry(60, 48, 24),
  mat('varying vec3 d;void main(){d=position;gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1);}', 'varying vec3 d;' + fs, u, { side: T.BackSide, depthWrite: false }));
const box = new T.BoxGeometry(1, 1, 1);

/* 1. Organic: a sliced slab standing in the heat, over black water */
const organic = new T.Group();
organic.add(dome('void main(){gl_FragColor=vec4(sky(d)*(.72+bass*.3),1);}'));
const SL = 30;
const slabMat = mat(`attribute float k;${VSN}void main(){
 float on=step(.72,h1(k+floor(t*4.33)))*(.25+bass*1.5);float off=(h1(k*3.1+floor(t*8.66))-.5)*on;
 vec3 p=position*vec3(4.,9./${SL}.,1.)+vec3(off*2.2,(k+.5)*9./${SL}.,off*.8);v=vec2(position.x+.5,(k+position.y+.5)/${SL}.);
 vec4 q=modelMatrix*vec4(p,1);w=q.xyz;n=mat3(modelMatrix)*normal;gl_Position=projectionMatrix*viewMatrix*q;}`,
`${VSN}void main(){vec3 e=normalize(w-cameraPosition),N=normalize(n);vec3 r=reflect(e,N);
 r.xy+=(ns(vec3(v*vec2(3.,9.),t*.2))-.5)*.16;float f=.13+.6*pow(1.-abs(dot(e,N)),3.);
 float edge=abs(N.z)>.5?smoothstep(.47,.5,abs(v.x-.5)):0.;
 vec3 c=sky(r)*f+edge*vec3(1.,.4,.12)*(.35+bass*1.2);gl_FragColor=vec4(c,1);}`, {}, { side: T.DoubleSide });
const slab = inst(box, SL, [['k', 1, i => i]], slabMat);
slab.position.set(0, -1.6, -10); slab.rotation.y = .16;
const twin = slab.clone(); twin.scale.y = -1;
const floor = new T.Mesh(new T.CircleGeometry(58, 64), mat(
  'varying vec3 w;void main(){vec4 q=modelMatrix*vec4(position,1);w=q.xyz;gl_Position=projectionMatrix*viewMatrix*q;}',
  `varying vec3 w;void main(){vec3 e=normalize(w-cameraPosition);float r=length(w.xz-vec2(0,-10));
  float rip=sin(r*3.2-t*4.)*exp(-r*.13)*(.02+bass*.09)+(ns(vec3(w.xz*1.4,t*.4))-.5)*.05;
  vec3 c=sky(vec3(e.x+rip,-e.y+abs(rip),e.z+rip));float f=.1+.55*pow(1.-abs(e.y),4.);
  gl_FragColor=vec4(c*f+vec3(1.,.4,.12)*max(rip,0.)*2.,.62+.3*f);}`, {}, { transparent: true }));
floor.rotation.x = -Math.PI / 2; floor.position.y = -1.6;
const R = Math.random;
const shards = inst(box, 170, [['a', 4, () => [R() * 6.283, 2.6 + R() ** 1.4 * 17, R() * 9 - 1, R()]]], mat(
  `attribute vec4 a;${VSN}varying float s;void main(){float g=a.x+t*(.02+.05*a.w);float c=cos(t*(.2+a.w)+a.x),b=sin(t*(.2+a.w)+a.x);
  vec3 p=position*vec3(.07,.32,.03)*(.5+a.w*2.2);p.xz=mat2(c,b,-b,c)*p.xz;p.xy=mat2(b,c,-c,b)*p.xy;n=normal;n.xz=mat2(c,b,-b,c)*n.xz;
  p+=vec3(sin(g)*a.y,a.z+sin(t*.4+a.x)*.25+bass*a.w*.35,-cos(g)*a.y);w=p;s=a.w;v=uv;gl_Position=projectionMatrix*viewMatrix*vec4(p,1);}`,
  `${VSN}varying float s;void main(){vec3 e=normalize(w-cameraPosition);vec3 c=sky(reflect(e,normalize(n)))*.8+.03;
  gl_FragColor=vec4(mix(c,vec3(1.,.9,.75),step(.9,s)*(.3+high)),1);}`));
organic.add(slab, twin, floor, shards);

/* 2. Datamosh: a canyon of pixels, pushed by the kick */
const mosh = new T.Group();
const RING = 34, ROWS = 46, LEN = ROWS * 1.05;
mosh.add(dome('void main(){d=normalize(d);float g=pow(max(0.,-d.z),24.);gl_FragColor=vec4(burn(.25+g*(.6+bass*.4))*g,1);}'.replace('d=normalize(d);', 'vec3 q=normalize(d);').replace('-d.z', '-q.z')));
mosh.add(inst(box, RING * ROWS, [['a', 3, i => [(i % RING) / RING * 6.28318, Math.floor(i / RING), R()]]], mat(
  `attribute vec3 a;varying vec3 col;varying float fog;varying vec2 v;varying float f;void main(){
  float z=mod(a.y*1.05+t*1.1,${LEN.toFixed(2)})-${(LEN - 11).toFixed(2)};float g=a.x+sin(z*.09+t*.1)*.35;
  float cell=ns(vec3(cos(a.x)*2.,sin(a.x)*2.,a.y*.33+floor(t*2.166)*.21));
  float push=smoothstep(.5,.8,cell)*(.5+bass*2.1);float r=5.6-push;
  vec3 p=position*vec3(1.02,.6+push*2.,1.02);vec2 o=vec2(cos(g),sin(g));vec2 tn=vec2(-o.y,o.x);
  vec3 q=vec3(tn*p.x+o*(r+p.y+.8),p.z+z);q.x+=sin(z*.12)*1.2*smoothstep(0.,-30.,z);
  vec3 nn=vec3(tn*normal.x+o*normal.y,normal.z);
  vec3 src=textureLod(heat,vec2(a.x/6.28318,fract(a.y*.021+.2+a.z*.05)),0.).rgb;
  f=.55+.45*max(0.,dot(nn,normalize(vec3(-o*.8,.6))));col=src*(.55+a.z*.6)+burn(.45+cell*.5)*push*.22;
  fog=smoothstep(-34.,-8.,z);v=uv;gl_Position=projectionMatrix*viewMatrix*vec4(q,1);}`,
  `varying vec3 col;varying float fog;varying vec2 v;varying float f;void main(){vec2 k=floor(v*4.);
  float b=.8+.4*h1(k.x+k.y*7.+floor(col.r*40.));float s=b*f*(.12+.88*fog)*1.1;gl_FragColor=vec4(col*vec3(s,pow(s,1.9),pow(s,1.3)),1);}`)));

/* 3. Cinema: a wide curved screen that lights the room */
const cinema = new T.Group();
const scr = { img: { value: heat.texture }, isVid: { value: 0 }, asp: { value: 16 / 9 } };
const PIX = `uniform sampler2D img;uniform float isVid,asp;
vec3 pic(vec2 u){return isVid>.5?texture2D(img,u).rgb:texture2D(img,vec2(.3+u.x*.4,.25+u.y*.5)).rgb;}
vec3 picV(vec2 u){return isVid>.5?textureLod(img,u,0.).rgb:textureLod(img,vec2(.3+u.x*.4,.25+u.y*.5),0.).rgb;}`;
const screenMat = dim => mat(`uniform float asp;varying vec2 v;void main(){v=uv;float W=min(12.6,6.9*asp),H=W/asp;float g=position.x*W/10.;
  vec4 q=modelMatrix*vec4(sin(g)*10.,position.y*H,-cos(g)*10.,1);gl_Position=projectionMatrix*viewMatrix*q;}`,
  `${PIX}varying vec2 v;void main(){vec3 c=pic(v);gl_FragColor=vec4(c*${dim},1);}`, scr, { side: T.DoubleSide });
const pg = new T.PlaneGeometry(1, 1, 48, 1);
const FY = -2.9, screen = new T.Mesh(pg, screenMat('1.')), mirror = new T.Mesh(pg, screenMat('.32'));
screen.position.y = 1.5; mirror.position.y = 2 * FY - 1.5; mirror.scale.y = -1;
screen.frustumCulled = mirror.frustumCulled = false;
const deck = new T.Mesh(new T.PlaneGeometry(40, 40), mat('varying vec3 w;void main(){vec4 q=modelMatrix*vec4(position,1);w=q.xyz;gl_Position=projectionMatrix*viewMatrix*q;}',
  'varying vec3 w;void main(){gl_FragColor=vec4(.012,.01,.014,.62+.3*smoothstep(-8.,2.,w.z));}', {}, { transparent: true }));
deck.rotation.x = -Math.PI / 2; deck.position.y = FY;
// wall slats take the colour of the nearest edge of the screen
const slats = inst(box, 56, [['a', 2, i => [i % 2 ? 1 : -1, Math.floor(i / 2)]]], mat(
  `${PIX}attribute vec2 a;varying vec3 c;varying float y,f;void main(){float z=-11.5+a.y*.72;vec3 p=position*vec3(.5,9.,.2)+vec3(a.x*(8.4+.3*sin(a.y*.9)),1.6,z);
  float near=1./(1.+max(0.,z+10.)*max(0.,z+10.)*.1);c=picV(vec2(.5+a.x*.44,.5+position.y*.7))*near;f=abs(normal.x)>.5?1.:.45;y=position.y;
  gl_Position=projectionMatrix*viewMatrix*vec4(p,1);}`,
  'varying vec3 c;varying float y,f;void main(){gl_FragColor=vec4(c*f*.55*(1.-abs(y)*1.3)+.006,1);}', scr));
const seats = inst(box, 36, [['a', 2, i => [(i % 12) - 5.5, Math.floor(i / 12)]]], mat(
  `${PIX}attribute vec2 a;varying vec3 c;varying float e;void main(){vec3 p=position*vec3(.78,1.15,.18)+vec3(a.x*1.02+sign(a.x)*.5,-2.35+a.y*.28,-6.6+a.y*1.45);
  c=picV(vec2(clamp(.5+a.x*.07,.05,.95),.2));e=max(normal.y,0.)+max(-normal.z,0.)*.4;gl_Position=projectionMatrix*viewMatrix*vec4(p,1);}`,
  'varying vec3 c;varying float e;void main(){gl_FragColor=vec4(c*e*.6+.01,1);}', scr));
cinema.add(dome('void main(){gl_FragColor=vec4(.004,.003,.006,1);}'), screen, mirror, deck, slats, seats);

const WORLDS = [['Organic', organic], ['Datamosh', mosh], ['Cinema', cinema]];
let world = 0;
WORLDS.forEach(w => scene.add(w[1]));
function setWorld(i) {
  world = (i + 3) % 3; pos.set(0, 0, 0);
  WORLDS.forEach((w, k) => w[1].visible = k === world);
  [...$('worlds').children].forEach((b, k) => b.setAttribute('aria-pressed', k === world));
  if (hasVideo && inVR) world === 2 ? video.play().catch(() => {}) : video.pause();
  syncAudio();
}

/* ---------- gaze menu, dot, message: all inside the 3D view ---------- */
const label = (text, w = 512, h = 160, px = 62) => {
  const c = document.createElement('canvas'); c.width = w; c.height = h; const x = c.getContext('2d');
  const paint = s => { x.fillStyle = '#000'; x.fillRect(0, 0, w, h); x.fillStyle = '#fff'; x.textAlign = 'center'; x.textBaseline = 'middle';
    x.font = `800 ${px}px "JetBrains Mono",Menlo,monospace`; const l = s.split('\n'); l.forEach((r, i) => x.fillText(r, w / 2, h / 2 + (i - (l.length - 1) / 2) * px * 1.25)); tex.needsUpdate = true; };
  const tex = new T.CanvasTexture(c); paint(text); return { tex, paint };
};
const TILEV = 'varying vec2 v;void main(){v=uv;gl_Position=projectionMatrix*modelViewMatrix*vec4(position,1);}';
const menu = new T.Group(); scene.add(menu);
const tiles = ['ORGANIC', 'DATAMOSH', 'CINEMA', 'RECENTER'].map((s, i) => {
  const l = label(s), m = new T.Mesh(new T.PlaneGeometry(.5, .156), mat(TILEV,
    `uniform sampler2D img;uniform float p,on;varying vec2 v;void main(){float a=texture2D(img,v).r;float fill=step(v.x,p);
    vec3 bg=mix(vec3(.03),vec3(1.,.353,.122),fill);bg=mix(bg,vec3(.95),on*(1.-fill));vec3 fg=mix(vec3(1),vec3(0),max(fill,on));
    vec2 b=step(vec2(.012,.04),v)*step(v,1.-vec2(.012,.04));gl_FragColor=vec4(mix(vec3(.75),mix(bg,fg,a),b.x*b.y),1);}`,
    { img: { value: l.tex }, p: { value: 0 }, on: { value: 0 } }, { depthTest: false, transparent: true }));
  const a = i < 3 ? (i - 1) * .4 : 0, pitch = i < 3 ? -.56 : -.75, d = 1.5;
  m.position.set(Math.sin(a) * Math.cos(pitch) * d, Math.sin(pitch) * d, -Math.cos(a) * Math.cos(pitch) * d);
  m.rotation.order = 'YXZ'; m.rotation.set(pitch, -a, 0); m.renderOrder = 10; menu.add(m);
  m.userData = { l, s, act: i < 3 ? () => setWorld(i) : () => recenter() };
  return m;
});
const note = label('', 1024, 320, 58);
const noteMesh = new T.Mesh(new T.PlaneGeometry(1.5, .47), mat(TILEV, 'uniform sampler2D img;varying vec2 v;void main(){float a=texture2D(img,v).r;gl_FragColor=vec4(vec3(a),.8);}', { img: { value: note.tex } }, { depthTest: false, transparent: true }));
noteMesh.renderOrder = 11; noteMesh.visible = false;
const dot = new T.Mesh(new T.PlaneGeometry(1, 1), mat(TILEV,
  `uniform float p;varying vec2 v;void main(){vec2 q=v*2.-1.;float r=length(q),a=atan(q.x,q.y)/6.2831853;a=a<0.?a+1.:a;
  float d=1.-smoothstep(.24,.3,r);float ring=smoothstep(.62,.68,r)*(1.-smoothstep(.9,.96,r))*step(a,p);
  gl_FragColor=vec4(mix(vec3(.72),vec3(1.,.5,.2),ring),max(d*.85,ring));}`, { p: { value: 0 } }, { depthTest: false, transparent: true }));
dot.renderOrder = 12;
const head = new T.PerspectiveCamera(90, 1, .05, 120);
head.add(dot, noteMesh); scene.add(head);
noteMesh.position.z = -2.2;
document.fonts?.load('800 60px "JetBrains Mono"').then(() => tiles.forEach(m => m.userData.l.paint(m.userData.s))).catch(() => {});

/* ---------- head tracking ---------- */
const qDev = new T.Quaternion(), qHead = new T.Quaternion(), qTmp = new T.Quaternion(), qYaw = new T.Quaternion();
const Q1 = new T.Quaternion(-Math.SQRT1_2, 0, 0, Math.SQRT1_2), Y = new T.Vector3(0, 1, 0), Z = new T.Vector3(0, 0, 1);
const eul = new T.Euler(), v3 = new T.Vector3();
let hasMotion = false, turn = 90, rotated = false, yaw0 = 0, dragYaw = 0, dragPitch = 0, first = true;
function onOrient(e) {
  if (e.alpha == null && e.beta == null) return;
  const r = Math.PI / 180;
  qDev.setFromEuler(eul.set((e.beta || 0) * r, (e.alpha || 0) * r, -(e.gamma || 0) * r, 'YXZ')).multiply(Q1);
  // Which side of the phone points up? Gravity says so even with rotation lock on.
  const up = v3.copy(Y).applyQuaternion(qTmp.copy(qDev).invert());
  if (rotated) turn = 90;
  else if (innerWidth < innerHeight) turn = 0;
  else if (Math.abs(up.x) > .35) turn = up.x > 0 ? 90 : -90;
  qDev.multiply(qTmp.setFromAxisAngle(Z, -turn * r));
  hasMotion = true;
}
const heading = q => { v3.set(0, 0, -1).applyQuaternion(q); return Math.atan2(-v3.x, -v3.z); };
function recenter() { yaw0 = hasMotion ? heading(qDev) : 0; dragYaw = dragPitch = stickYaw = 0; menuYaw = 0; pos.set(0, 0, 0); }
let menuYaw = 0;
const pos = new T.Vector3(), ROOM = [[30, 0, -10, 3.4], [2.6, 0, 0, 0], [4.5, 0, 0, 0]]; // reach, then the slab to walk around
let stickYaw = 0;
const axes = [0, 0, 0, 0];
const dz = v => Math.abs(v) < .16 ? 0 : (v - Math.sign(v) * .16) / .84;
function walk(dt) {
  const [lx, ly, rx, ry] = axes.map(dz), [far, sx, sz, sr] = ROOM[world];
  if (flat || !hasMotion) { dragYaw -= rx * dt * 1.9; dragPitch = Math.max(-1.45, Math.min(1.45, dragPitch - ry * dt * 1.5)); }
  else stickYaw -= rx * dt * 1.2;
  const h = heading(qHead), k = dt * 3;
  pos.x += (Math.cos(h) * lx - Math.sin(h) * -ly) * k; pos.z += (-Math.sin(h) * lx - Math.cos(h) * -ly) * k;
  const l = Math.hypot(pos.x, pos.z); if (l > far) { pos.x *= far / l; pos.z *= far / l; }
  const ax = pos.x - sx, az = pos.z - sz, al = Math.hypot(ax, az); if (sr && al < sr) { pos.x = sx + ax / al * sr; pos.z = sz + az / al * sr; }
}
function track(dt) {
  if (hasMotion && !flat) {
    if (first) { recenter(); first = false; }
    qTmp.copy(qYaw.setFromAxisAngle(Y, stickYaw - yaw0)).multiply(qDev);
    qHead.slerp(qTmp, 1 - Math.exp(-dt * 55)); // just enough to hide sensor jitter
  } else qHead.setFromEuler(eul.set(dragPitch, dragYaw, 0, 'YXZ'));
}

/* ---------- sound: the visuals follow whatever plays ---------- */
const song = new Audio(); song.loop = true;
let beatUrl = '';
fetch('beat.mp3').then(r => r.blob()).then(b => { beatUrl = URL.createObjectURL(b); if (!song.src) { song.src = beatUrl; if (inVR) syncAudio(); } });
const video = document.createElement('video');
video.playsInline = true; video.loop = true; video.setAttribute('playsinline', '');
let ac, an, bins, hasVideo = false, urlV, urlA;
function sound() {
  if (!ac) try {
    if (navigator.audioSession) navigator.audioSession.type = 'playback'; // ignore the iPhone silent switch
    ac = new (self.AudioContext || self.webkitAudioContext)();
    an = ac.createAnalyser(); an.fftSize = 1024; an.smoothingTimeConstant = .55; bins = new Uint8Array(512);
    an.connect(ac.destination);
    ac.createMediaElementSource(song).connect(an); ac.createMediaElementSource(video).connect(an);
  } catch { an = null; }
  ac?.resume?.().catch(() => {});
}
function syncAudio() {
  if (!inVR) { song.pause(); video.pause(); return; }
  world === 2 && hasVideo ? song.pause() : song.play().catch(() => {});
}
let floorB = 0;
function listen(dt) {
  let b = 0, h = 0;
  if (an && inVR && (!song.paused || !video.paused)) {
    an.getByteFrequencyData(bins);
    for (let i = 1; i < 5; i++) b += bins[i] / 1020;
    for (let i = 90; i < 260; i++) h += bins[i] / 43350;
    floorB += (b - floorB) * Math.min(1, dt * .8);
    b = Math.max(0, Math.min(1, (b - floorB * .8) * 2.6)); h = Math.min(1, h * 2.4);
  } else { const p = U.t.value * 130 / 60 % 1; b = Math.exp(-p * 5) * .6; h = .2; }
  const ease = (o, x) => { o.value += (x - o.value) * Math.min(1, dt * (x > o.value ? 26 : 7)); };
  ease(U.bass, b); ease(U.high, h);
}
$('video').onchange = e => {
  const f = e.target.files[0]; if (!f) return;
  if (urlV) URL.revokeObjectURL(urlV);
  video.src = urlV = URL.createObjectURL(f); video.load();
  video.onloadedmetadata = () => {
    scr.img.value?.isVideoTexture && scr.img.value.dispose();
    const x = new T.VideoTexture(video); scr.img.value = x; scr.isVid.value = 1;
    scr.asp.value = video.videoWidth / video.videoHeight || 16 / 9; hasVideo = true; setWorld(2);
    msg(`${f.name} is on the cinema screen. Choose Full screen or Cardboard to play it.`);
  };
  video.onerror = () => { hasVideo = false; scr.img.value = heat.texture; scr.isVid.value = 0; msg('This phone cannot play that video. Try an MP4 (H.264).'); };
};
$('music').onchange = e => {
  const f = e.target.files[0]; if (!f) return;
  if (urlA) URL.revokeObjectURL(urlA);
  song.src = urlA = URL.createObjectURL(f); msg(`${f.name} will play when you enter.`);
  song.onerror = () => { song.onerror = null; song.src = beatUrl; msg('That file did not play, so the MONOLITH beat is back.'); };
};

/* ---------- entering and leaving ---------- */
let inVR = false, lensTry = false, noteUntil = 0, burst = 0;
const app = self.MonolithApp; // the Android side; missing in a plain browser
const toast = (s, ms = 6000) => { $('toast').textContent = s; $('toast').hidden = false; clearTimeout(toast.i); toast.i = setTimeout(() => $('toast').hidden = true, ms); };
addEventListener('deviceorientation', onOrient);
function setMode(f) {
  flat = f; app?.landscape(inVR && !flat); recenter(); first = true;
  $('swap').textContent = flat ? 'CARDBOARD' : ''; $('swap').hidden = !flat; $('toast').hidden = true;
  noteUntil = inVR && !flat && touch && !lensTry ? performance.now() + 6000 : 0;
  if (inVR && !flat) setTimeout(() => { if (inVR && !flat && !hasMotion) { noteUntil = 0; toast('No motion sensor found. Use the right stick or drag to look around.'); } }, 1500);
  drawSettings.show(); layout();
}
function enter(f) {
  sound(); inVR = true; $('home').hidden = true; $('chrome').hidden = false; syncAudio();
  if (world === 2 && hasVideo) video.play().catch(() => {});
  setMode(f);
}
function exitVR() {
  inVR = false; $('set').hidden = true; $('home').hidden = false; $('chrome').hidden = true; noteUntil = 0;
  lensTry = false; recenter(); syncAudio(); app?.landscape(false); layout();
}
document.addEventListener('visibilitychange', () => {
  if (document.hidden || !inVR) { if (document.hidden) { song.pause(); video.pause(); } return; }
  syncAudio(); if (world === 2 && hasVideo) video.play().catch(() => {});
});
$('worlds').innerHTML = WORLDS.map(w => `<button>${w[0]}</button>`).join('');
[...$('worlds').children].forEach((b, i) => b.onclick = () => setWorld(i));
$('enter').onclick = () => enter(false); $('full').onclick = () => enter(true); $('swap').onclick = () => setMode(false); $('exit').onclick = exitVR;
$('gear').onclick = () => { $('set').hidden = !$('set').hidden; };
$('lens').onclick = () => { lensTry = true; enter(false); $('set').hidden = false; };

/* touch: drag looks around without a sensor; a tap picks what you look at, or recenters */
let ptr = null;
canvas.onpointerdown = e => { ptr = { x: e.clientX, y: e.clientY, m: 0 }; canvas.setPointerCapture(e.pointerId); };
canvas.onpointermove = e => {
  if (!ptr) return; let dx = e.clientX - ptr.x, dy = e.clientY - ptr.y; ptr.x = e.clientX; ptr.y = e.clientY; ptr.m += Math.abs(dx) + Math.abs(dy);
  if (rotated) [dx, dy] = [dy, -dx];
  if (flat || !hasMotion) { dragYaw += dx * .005; dragPitch = Math.max(-1.45, Math.min(1.45, dragPitch + dy * .005)); }
};
canvas.onpointerup = () => { if (ptr && ptr.m < 10) press(); ptr = null; };
canvas.onpointercancel = () => { ptr = null; };
function press() {
  if (!inVR || noteUntil > performance.now()) return;
  if (!$('set').hidden) { $('set').hidden = true; return; }
  if (hover) { hover.userData.act(); held = -1; } else if (hasMotion) recenter();
}
addEventListener('keydown', e => {
  if (!inVR || e.target.tagName === 'INPUT') return;
  if (e.key === 'Escape') exitVR(); else if (e.key === 'r') recenter();
  else if (e.key === 'ArrowRight') setWorld(world + 1); else if (e.key === 'ArrowLeft') setWorld(world - 1);
});
/* Xbox pad, standard order: A B X Y LB RB LT RT SELECT START L3 R3 up down left right */
let padWas = [], native = false;
function buttons(now) {
  const hit = i => now[i] && !padWas[i];
  if (hit(0) || hit(1) || hit(2) || hit(3) || hit(9)) padSeen();
  if (!inVR) {
    if (hit(4) || hit(14)) setWorld(world - 1); if (hit(5) || hit(15)) setWorld(world + 1);
    if (hit(0)) enter(true); else if (hit(9)) enter(false);
  } else {
    if (hit(0)) hover ? hover.userData.act() : setWorld(world + 1);
    if (hit(4) || hit(14)) setWorld(world - 1); if (hit(5) || hit(15)) setWorld(world + 1);
    if (hit(3)) { const m = world === 2 && hasVideo ? video : song; m.paused ? m.play().catch(() => {}) : m.pause(); }
    if (hit(2) || hit(11)) recenter();
    if (now[7] || now[6] || hit(8)) burst = 1;
    if (hit(9)) setMode(!flat); else if (hit(1)) $('set').hidden ? exitVR() : $('set').hidden = true;
  }
  padWas = now;
}
let seen = false;
function padSeen() { if (!seen) { seen = true; msg('Xbox control ready. A: full screen. Menu: Cardboard. LB and RB: change world.'); } }
self.monolithPad = (ax, bt) => { native = true; ax.forEach((v, i) => axes[i] = v); buttons(bt.split('').map(c => c === '1')); };
self.monolithBack = () => { if (!$('set').hidden) $('set').hidden = true; else if (inVR) exitVR(); else return false; return true; };
function pad() { // plain browser only; in the app the control arrives through monolithPad
  if (native) return;
  const g = [...(navigator.getGamepads?.() || [])].find(Boolean); if (!g) return;
  for (let i = 0; i < 4; i++) axes[i] = g.axes[i] || 0;
  buttons(g.buttons.map(b => b.pressed));
}

/* ---------- lens pass ---------- */
let W = 1, H = 1;
const lens = new T.ShaderMaterial({ depthTest: false, depthWrite: false,
  uniforms: { img: { value: rt.texture }, mm: { value: new T.Vector2() }, sep: { value: 62 }, shift: { value: 0 }, k: { value: 1 }, tan: { value: 1 } },
  vertexShader: 'varying vec2 v;void main(){v=position.xy;gl_Position=vec4(position.xy,0,1);}',
  fragmentShader: `uniform sampler2D img;uniform vec2 mm;uniform float sep,shift,k,tan;varying vec2 v;
  void main(){vec2 p=v*mm*.5;p.x-=shift;float e=step(0.,p.x);p.x-=(e-.5)*sep;p/=40.;float r=dot(p,p);
  vec2 s=p*(1.+k*(.34*r+.55*r*r))/tan;float d=max(abs(s.x),abs(s.y));float a=1.-smoothstep(1.-fwidth(d)*1.5,1.,d);
  if(a<=0.){gl_FragColor=vec4(0,0,0,1);return;}
  vec2 u=clamp(s*.5+.5,.001,.999);u.x=(u.x+e)*.5;gl_FragColor=vec4(texture2D(img,u).rgb*a,1);}` });
function layout() {
  const w = innerWidth, h = innerHeight, st = $('stage').style;
  rotated = inVR && !flat && h > w; // rotation lock on: turn the picture instead of the page
  [W, H] = rotated ? [h, w] : [w, h];
  st.width = W + 'px'; st.height = H + 'px'; st.transform = rotated ? `translate(${w}px,0) rotate(90deg)` : 'none';
  gl.setPixelRatio(Math.min(devicePixelRatio, inVR ? 3 : 1.5)); gl.setSize(W, H, false);
}
addEventListener('resize', layout);

/* ---------- frame ---------- */
let hover = null, held = 0, last = 0;
const ray = new T.Raycaster();
const eyeCam = new T.PerspectiveCamera(90, 1, .05, 120);
function gaze(dt, now) {
  v3.set(0, 0, -1).applyQuaternion(qHead);
  const pitch = Math.asin(Math.max(-1, Math.min(1, v3.y)));
  menu.visible = inVR && !flat && noteUntil < now;
  if (pitch > -.3) menuYaw = Math.atan2(-v3.x, -v3.z); // the menu follows you until you look down
  menu.rotation.y = menuYaw; menu.position.copy(pos); menu.updateMatrixWorld();
  ray.set(pos, v3);
  const hit = menu.visible ? ray.intersectObjects(tiles, false)[0] : null, on = hit?.object || null;
  if (on !== hover) { hover = on; held = 0; }
  if (on && held >= 0 && $('set').hidden) { held += dt / 1.1; if (held >= 1) { on.userData.act(); held = -1; } }
  const p = on && held > 0 ? held : 0;
  tiles.forEach((m, i) => { m.material.uniforms.p.value = m === on ? p : 0; m.material.uniforms.on.value = i === world ? 1 : 0; });
  dot.material.uniforms.p.value = p; dot.visible = inVR && !flat;
  const far = on ? 1.45 : 3; dot.position.z = -far; dot.scale.setScalar(far * .042);
  noteMesh.visible = noteUntil > now;
  if (noteMesh.visible) {
    const n = Math.ceil((noteUntil - now) / 1000);
    if (n !== gaze.n) note.paint(`PUT THE PHONE IN\nTHE HEADSET  ${gaze.n = n}`);
    if (noteUntil - now < 100) { recenter(); noteUntil = 0; }
  }
}
function draw(dt, now) {
  U.t.value += dt; listen(dt); pad(); if (inVR) walk(dt); track(dt); burst *= Math.exp(-dt * 6); U.bass.value = Math.max(U.bass.value, burst * 1.5);
  if (rotated !== (inVR && !flat && innerHeight > innerWidth)) layout();
  if (!inVR) qHead.setFromEuler(eul.set(world === 2 ? .1 : W < H ? .12 : .16, Math.sin(U.t.value * .13) * .2 + (W > H && world !== 1 ? .22 : 0), 0, 'YXZ'));
  gaze(dt, now); head.quaternion.copy(qHead); head.position.copy(pos); WORLDS[world][1].children[0].position.copy(pos); head.updateMatrixWorld();
  quad.material = heatMat; gl.setRenderTarget(heat); gl.render(quad, flatCam);
  if (!inVR || flat) {
    gl.setRenderTarget(null); eyeCam.position.copy(pos); eyeCam.quaternion.copy(qHead);
    eyeCam.aspect = W / H; eyeCam.fov = W < H ? 82 : 70; eyeCam.updateProjectionMatrix();
    gl.clear(); gl.render(scene, eyeCam);
  } else {
    const size = S.size, ppm = touch ? PPM : Math.min(H / (size + 8), W / (S.sep + size + 8));
    const half = Math.min(size, H / ppm - 1) / 80, r = half * half;
    const tan = half * (1 + S.curve * (.34 * r + .55 * r * r)), u = lens.uniforms;
    u.mm.value.set(W / ppm, H / ppm); u.sep.value = S.sep; u.shift.value = S.shift; u.k.value = S.curve; u.tan.value = tan;
    $('line').style.transform = `translateX(${S.shift * ppm}px)`;
    eyeCam.aspect = 1; eyeCam.fov = 2 * Math.atan(tan) * 180 / Math.PI; eyeCam.updateProjectionMatrix();
    eyeCam.quaternion.copy(qHead); gl.setRenderTarget(rt); rt.scissorTest = true;
    for (const e of [0, 1]) {
      eyeCam.position.set((e - .5) * .063 * S.depth, 0, 0).applyQuaternion(qHead).add(pos);
      rt.viewport.set(e * EYE, 0, EYE, EYE); rt.scissor.set(e * EYE, 0, EYE, EYE); gl.setRenderTarget(rt);
      gl.clear(); gl.render(scene, eyeCam);
    }
    quad.material = lens; gl.setRenderTarget(null); gl.render(quad, flatCam);
  }
  $('line').hidden = flat;
}
function loop(now) { requestAnimationFrame(loop); if (self.monolithVR.paused) return; const dt = Math.min(.05, (now - last) / 1000 || .016); last = now; draw(dt, now); }
self.monolithVR = { paused: false, draw, look: (y, p) => { dragYaw = y; dragPitch = p; }, setWorld, S }; // handy in the console
drawSettings(); layout(); setWorld(0); requestAnimationFrame(loop);
