// Keeps each picture beside the text that explains it: the picture stays on screen while the text scrolls.
// The pages are written as one column (picture, then text) and are regrouped here.
const imagem = el => el.matches('figure.figura:not(.desenho), div.galeria');

function par(midias, textos) {
  const caixa = document.createElement('div');
  const fica = document.createElement('div');
  const corre = document.createElement('div');
  caixa.className = 'par';
  fica.className = 'par-imagem';
  corre.className = 'par-texto';
  midias[0].before(caixa);
  fica.append(...midias);
  corre.append(...textos);
  caixa.append(fica, corre);
  const imgs = [...fica.querySelectorAll('img')];
  if (imgs.every(i => Number(i.getAttribute('width')) < 600)) caixa.classList.add('estreita');
}

for (const secao of document.querySelectorAll('main section[id]')) {
  const filhos = [...secao.children].filter(el => el.tagName !== 'H2');
  if (secao.id === 'criador') {
    // Here each step is a heading, its text and then the picture.
    let textos = [];
    for (const el of filhos) {
      if (el.tagName === 'H3') textos = [el];
      else if (imagem(el)) { if (textos.length) par([el], textos); textos = []; }
      else if (textos.length) textos.push(el);
    }
    continue;
  }
  if (secao.classList.contains('guia')) continue;
  let midias = [], textos = [];
  const fechar = () => {
    if (midias.length && textos.length) par(midias, textos);
    midias = [];
    textos = [];
  };
  for (const el of filhos) {
    if (imagem(el)) { fechar(); midias = [el]; }
    else if (midias.length && !el.matches('p.centro')) textos.push(el);
  }
  fechar();
}

// A click on a picture shows it at full size.
const lupa = document.createElement('dialog');
lupa.className = 'lupa';
lupa.append(document.createElement('img'));
document.body.append(lupa);
lupa.addEventListener('click', () => lupa.close());
document.addEventListener('click', ev => {
  const img = ev.target.closest('main img.tela, main img.janela, section img.tela');
  if (!img || lupa.open) return;
  const grande = lupa.firstChild;
  grande.src = img.currentSrc || img.src;
  grande.alt = img.alt;
  grande.style.width = `${img.getAttribute('width')}px`;
  lupa.showModal();
});
