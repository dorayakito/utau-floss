// The table of contents follows the page: marks the section on screen, and on narrow screens folds into a bar.
const sumario = document.querySelector('.sumario');
const links = [...sumario.querySelectorAll('a[href^="#"]')];
const secoes = [...document.querySelectorAll('main section[id]')];
const atual = sumario.querySelector('.atual');
const estreita = matchMedia('(max-width: 860px)');

function marcar() {
  // The last section that has passed a third of the window; at the end of the page, the last one
  const fim = innerHeight + scrollY >= document.documentElement.scrollHeight - 2;
  const secao = fim ? secoes.at(-1) : secoes.filter(s => s.getBoundingClientRect().top <= innerHeight / 3).at(-1);
  for (const a of links) {
    const aqui = secao !== undefined && a.hash === '#' + secao.id;
    if (aqui === a.hasAttribute('aria-current')) continue;
    a.toggleAttribute('aria-current', aqui);
    if (aqui) a.setAttribute('aria-current', 'location');
    // Keep the marked entry in sight when the column itself scrolls; the page is not moved
    if (aqui && !estreita.matches) {
      const caixa = sumario.getBoundingClientRect(), item = a.getBoundingClientRect();
      if (item.top < caixa.top) sumario.scrollTop -= caixa.top - item.top + 8;
      else if (item.bottom > caixa.bottom) sumario.scrollTop += item.bottom - caixa.bottom + 8;
    }
  }
  atual.textContent = sumario.querySelector('a[aria-current]')?.textContent ?? '';
}

function ajustar() { sumario.open = !estreita.matches; }
estreita.addEventListener('change', ajustar);
sumario.addEventListener('click', e => { if (estreita.matches && e.target.closest('a')) sumario.open = false; });
addEventListener('scroll', marcar, { passive: true });
addEventListener('resize', marcar);
// The language button rewrites the names
new MutationObserver(() => requestAnimationFrame(marcar)).observe(document.documentElement, { attributeFilter: ['lang'] });
ajustar();
marcar();
