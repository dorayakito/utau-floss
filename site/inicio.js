// Language: data-en holds the English of each text, as in the rest of the site.
const textos = [...document.querySelectorAll('[data-en]')].map(e => [e, e.innerHTML, e.dataset.en]);
const imagens = [...document.querySelectorAll('[data-en-src]')].map(e => [e, e.getAttribute('src'), e.dataset.enSrc, e.alt, e.dataset.enAlt]);
const idioma = document.getElementById('idioma');
function falar(en) {
  document.documentElement.lang = en ? 'en' : 'pt-BR';
  for (const [e, pt, ing] of textos) e.innerHTML = en ? ing : pt;
  for (const [e, pt, ing, apt, aen] of imagens) { e.src = en ? ing : pt; e.alt = en ? aen : apt; }
  idioma.textContent = en ? 'PT' : 'EN';
}
if (idioma.dataset.outra) {
  // Published site: each language has its own URL (scripts/build_site.py).
  idioma.addEventListener('click', () => location.assign(idioma.dataset.outra + location.hash));
} else {
  // Opened straight from site/: the texts are swapped in place.
  idioma.addEventListener('click', () => {
    const en = document.documentElement.lang !== 'en';
    try { sessionStorage.setItem('idioma', en ? 'en' : 'pt'); } catch {}
    falar(en);
    mostrarTema();
  });
  try { if (sessionStorage.getItem('idioma') === 'en') falar(true); } catch {}
}

iniciarTema(); // tema.js

// The hero: scrolling takes the stack of layers apart and explains them one at a time, with the code,
// then lays them down as the screen. The explanations are the ones in #por-dentro (shown as a list
// when there is no room or motion for this).
const heroi = document.querySelector('.heroi'), pilha = heroi.querySelector('.pilha');
const folhas = [...pilha.querySelectorAll('.folha')], passos = [...heroi.querySelectorAll('.legenda button')];
const partes = [...document.querySelectorAll('#por-dentro .parte')];
const cinema = matchMedia('(min-width: 1000px) and (min-height: 680px) and (prefers-reduced-motion: no-preference)');
const quadro = Object.assign(document.createElement('div'), { className: 'quadro' });
const trecho = Object.assign(document.createElement('div'), { className: 'trecho' });
heroi.querySelector('.cena').append(quadro, trecho);
const INICIO = .06, PASSO = .13, FIM = INICIO + 5 * PASSO; // where each layer has its turn
const ASSENTA = .85; // the big screen moves aside for its own explanation
const suave = v => { v = Math.min(1, Math.max(0, v)); return v * v * (3 - 2 * v); };
const mistura = (a, b, t) => a + (b - a) * t;
function encher(k) {
  const chave = k + document.documentElement.lang;
  if (quadro.dataset.k === chave) return;
  quadro.dataset.k = chave;
  quadro.innerHTML = partes[k].querySelector('.conta').innerHTML;
  trecho.replaceChildren(partes[k].querySelector('.codigo').cloneNode(true));
}
function encenar() {
  if (!cinema.matches) return;
  const r = heroi.getBoundingClientRect(), p = Math.min(1, Math.max(0, -r.top / (r.height - innerHeight)));
  const atual = p >= ASSENTA ? 5 : p < INICIO * .8 || p >= FIM ? -1 : Math.min(4, Math.max(0, Math.floor((p - INICIO) / PASSO)));
  if (atual >= 0) encher(atual);
  // The column beside the text: the stack above, the code below
  const x0 = Math.max(24, innerWidth / 2 - 610) + 390, larguraCol = Math.min(820, innerWidth - x0 - 24);
  const meioCol = x0 + larguraCol / 2 - innerWidth / 2;
  trecho.style.left = x0 + 'px';
  trecho.style.width = larguraCol + 'px';
  const topo = 84, baixo = innerHeight - 70 - (atual >= 0 ? trecho.offsetHeight + 16 : 320);
  const alto = Math.max(190, baixo - topo), meioY = topo + alto / 2 - innerHeight / 2;
  const w = Math.min(1100, innerWidth - 80, (innerHeight - 190) * 1.675);
  const vaoCol = Math.min(44, alto * .09);
  // Only the layer in turn has to fit: it stays in the middle, and the faint ones may pass the edges
  const pw = Math.min(460, larguraCol * .6, (alto - 10) / .6);
  const vez = Math.min(4, Math.max(0, (p - INICIO) / PASSO - .5)), centro = (vez - 2) * vaoCol * .85;
  const a = suave(p / INICIO), chato = suave((p - FIM) / .06), tela = suave((p - FIM - .035) / .04);
  const lado = suave((p - (ASSENTA - .03)) / .05);
  const inicial = Math.min(400, innerWidth * .32) / w;
  const s = mistura(mistura(mistura(inicial, pw / w, a), 1, chato), Math.min(larguraCol, alto * 1.675) / w, lado);
  const x = mistura(mistura(mistura(innerWidth * .23, meioCol, a), 0, chato), meioCol, lado);
  const y = mistura(mistura(mistura(0, meioY + centro, a), 0, chato), meioY, lado);
  const vao = mistura(mistura(20, vaoCol, a), 0, chato);
  heroi.style.setProperty('--w', w + 'px');
  heroi.style.setProperty('--a', a.toFixed(3));
  heroi.style.setProperty('--vis', a > .05 ? 'visible' : 'hidden');
  heroi.querySelector('.texto').inert = a > .9;
  pilha.style.transform = `translate(${x}px, ${y}px) scale3d(${s}, ${s}, ${s}) rotateX(${58 * (1 - chato)}deg) rotateZ(${-45 * (1 - chato)}deg)`;
  folhas.forEach((f, k) => {
    const vez = k === atual && k < 5;
    f.style.transform = `translateZ(${((k - 2) * vao + (vez ? 26 * (1 - chato) : 0)) / s}px)`;
    f.style.opacity = k === 5 ? tela : (atual < 0 || atual > 4 || vez ? 1 : k > atual ? .07 : .3) * (1 - suave((p - FIM - .06) / .02));
  });
  passos.forEach((b, k) => b.setAttribute('aria-current', k === atual ? 'step' : 'false'));
  for (const e of [quadro, trecho]) {
    e.style.opacity = atual >= 0 ? 1 : 0;
    e.style.visibility = atual >= 0 ? 'visible' : 'hidden';
  }
}
function preparar() {
  heroi.classList.toggle('cinema', cinema.matches);
  document.getElementById('por-dentro').hidden = cinema.matches;
  if (!cinema.matches) for (const e of [pilha, ...folhas]) e.removeAttribute('style');
  encenar();
}
for (const b of passos) b.addEventListener('click', () => {
  const k = +b.dataset.k, p = k === 5 ? .95 : INICIO + (k + .5) * PASSO;
  scrollTo({ top: heroi.offsetTop + p * (heroi.offsetHeight - innerHeight), behavior: 'smooth' });
});
addEventListener('scroll', encenar, { passive: true });
addEventListener('resize', preparar);
cinema.addEventListener('change', preparar);
document.getElementById('idioma').addEventListener('click', encenar);
preparar();

// Screenshots as a deck: the chosen one in front, the next ones peeking behind
const cartas = [...document.querySelectorAll('.cartas img')];
const abas = [...document.querySelectorAll('#programa .abas button')];
let carta = 0;
function mostrar(i) {
  carta = (i + cartas.length) % cartas.length;
  cartas.forEach((c, k) => {
    const d = (k - carta + cartas.length) % cartas.length;
    c.style.transform = `translateY(${-Math.min(d, 3) * 16}px) scale(${1 - Math.min(d, 3) * .045})`;
    c.style.zIndex = cartas.length - d;
    c.style.opacity = d > 2 ? 0 : 1;
    c.style.filter = d ? 'brightness(.7)' : '';
    c.setAttribute('aria-hidden', d > 0);
  });
  abas.forEach((b, k) => b.setAttribute('aria-pressed', k === carta));
}
for (const b of abas) b.addEventListener('click', () => mostrar(+b.dataset.i));
document.querySelector('.giro.antes').addEventListener('click', () => mostrar(carta - 1));
document.querySelector('.giro.depois').addEventListener('click', () => mostrar(carta + 1));
mostrar(0);

// The numbered list and its preview
const salas = [...document.querySelectorAll('.sala')];
function abrir(s) {
  for (const o of salas) o.setAttribute('aria-pressed', o === s);
  for (const im of document.querySelectorAll('.previa img')) im.hidden = im.dataset.i !== s.dataset.i;
}
for (const s of salas) for (const ev of ['click', 'mouseenter', 'focus']) s.addEventListener(ev, () => abrir(s));

// The phonemizer demo, drawn as the program draws it: each recording starts before its note
// (preutterance) and its envelope crosses the previous one (overlap).
// Each sample: alias, start, overlap, end of the fade out, color
const amostras = {
  cv: [['ka', 140, 26, 524, 0], ['za', 488, 36, 940, 1]],
  vcv: [['- ka', 130, 24, 500, 0], ['a za', 400, 100, 940, 1]],
  cvvc: [['ka', 140, 26, 450, 0], ['a z', 390, 60, 522, 2], ['za', 488, 34, 940, 1]],
  // Portuguese, "cosmos" (k oh z + m u s): what the program's BRAPA phonemizers give with real banks
  vccv: [['k oh', 140, 26, 430, 0], ['oh z', 390, 40, 500, 2], ['z m', 486, 14, 536, 1], ['m u', 524, 12, 920, 0], ['u s-', 880, 40, 975, 2]],
  cvc: [['k oh', 140, 26, 430, 0], ['oh z', 390, 40, 536, 2], ['m u', 524, 12, 920, 0], ['u s', 880, 40, 975, 1]],
};
const cores = ['#7fb2f5', '#f2a6b8', '#e8a552'];
const rolo = document.getElementById('rolo-fono');
function el(tag, a, texto) {
  const e = document.createElementNS('http://www.w3.org/2000/svg', tag);
  for (const k in a) e.setAttribute(k, a[k]);
  if (texto) e.textContent = texto;
  rolo.appendChild(e);
  return e;
}
function onda(ini, fim, sobe, desce, y, cor) {
  const cima = [], baixo = [];
  for (let x = ini; x <= fim; x += 5) {
    const env = Math.min(1, (x - ini) / sobe, (fim - x) / desce);
    const a = Math.max(1, 20 * env * (.72 + .28 * Math.abs(Math.sin(x * .37) * Math.cos(x * .11))));
    cima.push(`${x},${y - a}`); baixo.unshift(`${x},${y + a}`);
  }
  el('polygon', { points: cima.concat(baixo).join(' '), fill: cor, opacity: .5 });
}
function desenha(m) {
  rolo.replaceChildren();
  const encontro = m === 'vccv' || m === 'cvc';
  for (let y = 40; y < 250; y += 34) el('line', { x1: 0, x2: 1000, y1: y, y2: y, stroke: '#24305a' });
  for (let x = 40; x < 1000; x += 90) el('line', { x1: x, x2: x, y1: 0, y2: 380, stroke: '#24305a' });
  const notas = [[encontro ? 'k oh z' : 'ka', 200, 560, 74], [encontro ? 'm u s' : 'za', 560, 940, 40]];
  for (const [letra, x1, x2, y] of notas) {
    el('rect', { x: x1, y, width: x2 - x1, height: 40, rx: 3, fill: '#2b4a86', stroke: '#7fb2f5', 'stroke-width': 2 });
    el('text', { x: x1 + 14, y: y + 27, fill: '#fff', 'font-size': 22, 'font-weight': 700 }, letra);
  }
  const lista = amostras[m];
  const ocupado = [0, 0]; // where each row of alias tags is taken up to
  lista.forEach(([alias, ini, ov, fim, c], i) => {
    const prox = lista[i + 1], desce = prox ? prox[2] : 24;
    const alto = 160, baixo = 204;
    el('polyline', { points: `${ini},${baixo} ${ini + ov},${alto} ${fim - desce},${alto} ${fim},${baixo}`, fill: 'none', stroke: cores[c], 'stroke-width': 3, 'stroke-linejoin': 'round' });
    el('circle', { cx: ini + ov, cy: alto, r: 4, fill: cores[c] });
    const larg = alias.length * 9 + 12, fila = ini >= ocupado[0] ? 0 : 1;
    ocupado[fila] = ini + larg + 3;
    el('rect', { x: ini, y: alto - 24 - fila * 20, width: larg, height: 18, rx: 3, fill: '#111a33', stroke: cores[c], 'stroke-dasharray': '4 3' });
    el('text', { x: ini + 6, y: alto - 11 - fila * 20, fill: '#e6eeff', 'font-size': 14 }, alias);
    onda(ini, fim, ov, desce, 236 + (i % 2) * 14, cores[c]);
  });
  el('path', { d: 'M200 94 H530 C560 94 556 60 590 60 H930', fill: 'none', stroke: '#ff7d95', 'stroke-width': 2.5 });
  el('line', { x1: 0, x2: 1000, y1: 204, y2: 204, stroke: '#3a4a7c' });
  el('text', { x: 14, y: 186, fill: '#a9b5d0', 'font-size': 14 }, 'envelope');
  // preutterance and overlap of the second note's first recording
  const [, ini, ov] = lista.find(a => a[0] === 'm u') || lista[1];
  for (const x of [ini, ini + ov, 560]) el('line', { x1: x, x2: x, y1: 60, y2: 296, stroke: '#e6eeff', 'stroke-dasharray': '2 5', opacity: .6 });
  el('rect', { x: ini, y: 278, width: ov, height: 8, fill: '#f2a6b8' });
  el('text', { x: ini + ov / 2, y: 304, fill: '#f2a6b8', 'font-size': 14, 'text-anchor': 'middle' }, 'overlap');
  el('path', { d: `M${ini} 312 v8 H560 v-8`, fill: 'none', stroke: '#e6eeff' });
  el('text', { x: (ini + 560) / 2, y: 336, fill: '#e6eeff', 'font-size': 14, 'text-anchor': 'middle' }, 'preutterance');
  // the phoneme lane: consonants in amber, vowels in blue
  const fonemas = encontro ? [['k', 140, 200], ['oh', 200, 430], ['z', 430, 524], ['m', 524, 560], ['u', 560, 880], ['s', 880, 975]]
    : [['k', 140, 200], ['a', 200, 490], ['z', 490, 560], ['a', 560, 940]];
  for (const [f, x1, x2] of fonemas) {
    const cons = !/^[aeiou]/.test(f);
    el('rect', { x: x1, y: 346, width: x2 - x1, height: 28, fill: cons ? '#8a6230' : '#2b4c86', stroke: cons ? '#e8a552' : '#7fb2f5' });
    el('text', { x: (x1 + x2) / 2, y: 366, fill: '#fff', 'font-size': 16, 'text-anchor': 'middle' }, f);
  }
  el('line', { class: 'agulha-fono', x1: 50, x2: 50, y1: 0, y2: 380, stroke: '#ff7d95', 'stroke-width': 2 });
}
const metodos = document.querySelector('.metodos');
metodos.hidden = false;
metodos.addEventListener('click', ev => {
  const b = ev.target.closest('button');
  if (!b) return;
  for (const o of metodos.querySelectorAll('button')) o.setAttribute('aria-pressed', o === b);
  for (const p of document.querySelectorAll('.explica p')) p.hidden = p.dataset.m !== b.dataset.m;
  desenha(b.dataset.m);
});
desenha('vcv');

// The visitor's system comes marked in the downloads
const ua = navigator.userAgent;
const meu = /Android/.test(ua) ? 'Android' : /Windows/.test(ua) ? 'Windows' : /Macintosh/.test(ua) ? 'Macintosh'
  : /aarch64|arm64/.test(ua) ? 'Linux aarch64' : /Linux/.test(ua) ? 'Linux x86' : '';
document.querySelector(`[data-ua="${meu}"]`)?.classList.add('sua');

// Blocks come in as they are reached, also the ones jumped over
const olho = new IntersectionObserver(es => {
  for (const e of es) if (e.isIntersecting) { e.target.classList.add('visto'); olho.unobserve(e.target); }
}, { rootMargin: '100000px 0px -10% 0px' });
document.querySelectorAll('.revela').forEach(e => olho.observe(e));
