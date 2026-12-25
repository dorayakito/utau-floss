// Search and open/close for the code map.
(() => {
  const busca = document.getElementById('busca');
  if (!busca) return;
  const pastas = [...document.querySelectorAll('#mapa .grupo details.pasta')];
  const grupos = [...document.querySelectorAll('#mapa .grupo')];
  const conta = document.querySelector('.busca-conta');
  const simples = s => s.normalize('NFD').replace(/\p{M}/gu, '').toLowerCase();

  function filtrar() {
    const termo = simples(busca.value.trim());
    let achados = 0;
    for (const pasta of pastas) {
      const caminho = simples(pasta.querySelector('summary').textContent);
      let nesta = 0;
      for (const linha of [...pasta.querySelectorAll('tr')].slice(1)) {
        const bate = !termo || caminho.includes(termo) || simples(linha.textContent).includes(termo);
        linha.hidden = !bate;
        if (bate) nesta++;
      }
      pasta.hidden = nesta === 0;
      pasta.open = termo !== '' && nesta > 0;
      achados += nesta;
    }
    for (const g of grupos) g.hidden = !g.querySelector('details.pasta:not([hidden])');
    const en = document.documentElement.lang === 'en';
    conta.textContent = !termo ? ''
      : achados === 0 ? (en ? 'Nothing found.' : 'Nada encontrado.')
      : achados === 1 ? (en ? '1 result' : '1 resultado')
      : `${achados} ${en ? 'results' : 'resultados'}`;
  }

  busca.addEventListener('input', filtrar);
  document.getElementById('abrir').addEventListener('click', () => pastas.forEach(p => { p.open = true; }));
  document.getElementById('fechar').addEventListener('click', () => pastas.forEach(p => { p.open = false; }));
  // The language button rewrites the rows
  new MutationObserver(() => { if (busca.value) filtrar(); }).observe(document.documentElement, { attributeFilter: ['lang'] });
})();
