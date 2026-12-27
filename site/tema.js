// Light or dark: the system's choice until the visitor picks one with the button, which is remembered.
const escuroDoSistema = matchMedia('(prefers-color-scheme: dark)');

function temaGuardado() {
  try { return localStorage.getItem('tema'); } catch { return null; } // storage may be blocked
}

function aplicarTema(tema) {
  document.documentElement.dataset.tema = tema;
  mostrarTema();
}

/** The button's icon follows the theme (estilo.css); its name says what it switches to. */
function mostrarTema() {
  const botao = document.getElementById('tema');
  if (!botao) return;
  const escuro = document.documentElement.dataset.tema === 'escuro';
  const en = document.documentElement.lang === 'en';
  botao.setAttribute('aria-label', escuro
    ? (en ? 'Switch to light theme' : 'Mudar para o tema claro')
    : (en ? 'Switch to dark theme' : 'Mudar para o tema escuro'));
}

function iniciarTema() {
  mostrarTema();
  document.getElementById('tema').addEventListener('click', () => {
    const tema = document.documentElement.dataset.tema === 'escuro' ? 'claro' : 'escuro';
    try { localStorage.setItem('tema', tema); } catch {}
    aplicarTema(tema);
  });
}

aplicarTema(temaGuardado() || (escuroDoSistema.matches ? 'escuro' : 'claro'));
escuroDoSistema.addEventListener('change', e => {
  if (!temaGuardado()) aplicarTema(e.matches ? 'escuro' : 'claro');
});
