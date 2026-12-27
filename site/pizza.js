// Animated pie chart of the lines in the repository. The data is in the page, as JSON.
(() => {
  const caixa = document.querySelector('.pizza');
  if (!caixa) return;
  const dados = JSON.parse(caixa.querySelector('.pizza-dados').textContent);
  const svg = caixa.querySelector('svg'), legenda = caixa.querySelector('.pizza-legenda');
  const leitura = caixa.querySelector('.pizza-leitura');
  const botoes = [...caixa.querySelectorAll('[data-grafico]')];
  const parado = matchMedia('(prefers-reduced-motion: reduce)');
  let grafico = 'todo', fatias = [], quadro = 0;

  const en = () => document.documentElement.lang === 'en';
  const nome = d => d[en() ? 1 : 0];
  const numero = n => n.toLocaleString(en() ? 'en-US' : 'pt-BR');
  const parte = (n, total) => (100 * n / total).toLocaleString(en() ? 'en-US' : 'pt-BR', { maximumFractionDigits: 1 }) + '%';
  const total = () => dados[grafico].reduce((soma, d) => soma + d[2], 0);

  // A slice from angle a to angle b, clockwise from twelve o'clock
  function caminho(a, b) {
    const ponto = x => `${(100 * Math.sin(x)).toFixed(3)} ${(-100 * Math.cos(x)).toFixed(3)}`;
    return `M0 0L${ponto(a)}A100 100 0 ${b - a > Math.PI ? 1 : 0} 1 ${ponto(b)}Z`;
  }

  function varrer(p) {
    let a = 0;
    for (const f of fatias) {
      const b = a + 2 * Math.PI * f.parte * p;
      f.el.setAttribute('d', caminho(a, b));
      a = b;
    }
  }

  function animar() {
    cancelAnimationFrame(quadro);
    if (parado.matches) return varrer(1);
    let inicio;
    const passo = agora => {
      inicio ??= agora;
      const x = Math.min(1, (agora - inicio) / 1200);
      varrer(1 - (1 - x) ** 3);
      if (x < 1) quadro = requestAnimationFrame(passo);
    };
    varrer(0);
    quadro = requestAnimationFrame(passo);
  }

  function destacar(i) {
    const soma = total();
    fatias.forEach((f, j) => {
      const meio = 2 * Math.PI * f.meio;
      f.el.style.transform = i === j ? `translate(${6 * Math.sin(meio)}px, ${-6 * Math.cos(meio)}px)` : '';
      f.el.style.opacity = i === null || i === j ? 1 : .45;
      f.li.classList.toggle('marcada', i === j);
    });
    const d = i === null ? null : dados[grafico][i];
    leitura.textContent = d
      ? `${nome(d)}: ${numero(d[2])} ${en() ? 'lines' : 'linhas'} (${parte(d[2], soma)})`
      : `Total: ${numero(soma)} ${en() ? 'lines' : 'linhas'}`;
  }

  function montar() {
    const soma = total();
    svg.setAttribute('aria-label', en() ? 'Pie chart of lines' : 'Gráfico de pizza das linhas');
    svg.replaceChildren();
    legenda.replaceChildren();
    let antes = 0;
    fatias = dados[grafico].map((d, i) => {
      const el = document.createElementNS('http://www.w3.org/2000/svg', 'path');
      el.setAttribute('class', 's' + (i + 1));
      svg.append(el);
      const li = document.createElement('li');
      li.tabIndex = 0;
      li.innerHTML = `<i class="s${i + 1}"></i><span></span><b></b><em></em>`;
      li.children[1].textContent = nome(d);
      li.children[2].textContent = numero(d[2]);
      li.children[3].textContent = parte(d[2], soma);
      legenda.append(li);
      for (const alvo of [el, li]) {
        alvo.addEventListener('pointerenter', () => destacar(i));
        alvo.addEventListener('pointerleave', () => destacar(null));
      }
      li.addEventListener('focus', () => destacar(i));
      li.addEventListener('blur', () => destacar(null));
      const f = { el, li, parte: d[2] / soma, meio: (antes + d[2] / 2) / soma };
      antes += d[2];
      return f;
    });
    destacar(null);
  }

  for (const botao of botoes) {
    botao.addEventListener('click', () => {
      grafico = botao.dataset.grafico;
      for (const b of botoes) b.setAttribute('aria-pressed', b === botao);
      montar();
      animar();
    });
  }
  new MutationObserver(() => { montar(); varrer(1); }).observe(document.documentElement, { attributeFilter: ['lang'] });
  montar();
  varrer(parado.matches ? 1 : 0);
  // The sweep starts when the chart comes on screen
  new IntersectionObserver((vistos, obs) => {
    if (vistos.some(v => v.isIntersecting)) { obs.disconnect(); animar(); }
  }, { threshold: .4 }).observe(svg);
})();
