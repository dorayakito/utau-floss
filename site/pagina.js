// Language: the pages are written in Portuguese and data-en holds the English of each text.
const fontes = [...document.querySelectorAll('[data-en-src]')].map(el => [el, el.getAttribute('src'), el.dataset.enSrc]);
const botao = document.getElementById('idioma');
const textos = [...document.querySelectorAll('[data-en]')].map(el => [el, el.innerHTML, el.dataset.en]);
const imagens = [...document.querySelectorAll('[data-en-alt]')].map(el => [el, el.alt, el.dataset.enAlt]);

function mostrarIdioma(en) {
  document.documentElement.lang = en ? 'en' : 'pt-BR';
  for (const [el, pt, ing] of textos) el.innerHTML = en ? ing : pt;
  for (const [el, pt, ing] of imagens) el.alt = en ? ing : pt;
  for (const [el, pt, ing] of fontes) el.setAttribute('src', en ? ing : pt);
  botao.textContent = en ? 'PT' : 'EN';
  botao.lang = en ? 'pt-BR' : 'en';
  botao.setAttribute('aria-label', en ? 'Mudar para português' : 'Switch to English');
  globalThis.mostrarSugestao?.(); // the home page only
  mostrarTema();
}

iniciarTema();

// On a phone the list of pages opens with a button.
const menu = document.getElementById('menu'), paginas = document.getElementById('paginas');
menu.addEventListener('click', () => {
  menu.setAttribute('aria-expanded', paginas.classList.toggle('aberto'));
});
document.addEventListener('keydown', ev => {
  if (ev.key !== 'Escape' || !paginas.classList.contains('aberto')) return;
  paginas.classList.remove('aberto');
  menu.setAttribute('aria-expanded', false);
  menu.focus();
});

// The line under the bar shows only when there is page behind it (estilo.css).
const marcarRolagem = () => document.documentElement.classList.toggle('rolou', scrollY > 4);
addEventListener('scroll', marcarRolagem, { passive: true });
marcarRolagem();

if (botao.dataset.outra) {
  // Published site: each language has its own URL (scripts/build_site.py).
  botao.addEventListener('click', () => location.assign(botao.dataset.outra + location.hash));
  globalThis.mostrarSugestao?.();
} else {
  // Opened straight from site/: the texts are swapped in place.
  botao.addEventListener('click', () => {
    const en = document.documentElement.lang !== 'en';
    try { sessionStorage.setItem('idioma', en ? 'en' : 'pt'); } catch {}
    mostrarIdioma(en);
  });
  let guardado = null;
  try { guardado = sessionStorage.getItem('idioma'); } catch {}
  mostrarIdioma(guardado === 'en');
}
