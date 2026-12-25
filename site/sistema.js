// Suggests the download for the visitor's system. When it cannot tell, the button stays "Download".

/** @returns {{nome: string, arquivos: [string, string][]} | null} label and end of the file name */
function detectarSistema(ua, arquitetura = '', bits = '', toques = 0) {
  const arm = arquitetura === 'arm' || /aarch64|arm64/i.test(ua);
  if (/Android/i.test(ua)) {
    const curto = bits === '32' || /armv7/i.test(ua);
    return { nome: 'Android', arquivos: [[curto ? 'APK 32-bit' : 'APK', curto ? 'armeabi-v7a' : 'arm64-v8a']] };
  }
  // iPhone and iPad have no build; an iPad says it is a Mac, but has a touch screen.
  if (/iPhone|iPad|iPod/.test(ua) || (/Macintosh/.test(ua) && toques > 1)) return null;
  if (/Windows/.test(ua)) return { nome: 'Windows', arquivos: [['.exe', 'windows-x64-setup.exe']] };
  if (/Macintosh/.test(ua)) {
    // The user agent says "Intel" on every Mac: without the architecture, offer both.
    const silicon = ['Apple Silicon', 'macos-arm64.dmg'], intel = ['Intel', 'macos-x86_64.dmg'];
    return { nome: 'macOS', arquivos: arquitetura === 'arm' ? [silicon] : arquitetura === 'x86' ? [intel] : [silicon, intel] };
  }
  if (/Linux/.test(ua) && !/CrOS/.test(ua)) {
    const cpu = arm ? 'aarch64' : 'x86_64';
    if (/Ubuntu|Debian/.test(ua)) return { nome: 'Linux', arquivos: [['.deb', `linux-${cpu}.deb`]] };
    if (/Fedora/.test(ua)) return { nome: 'Linux', arquivos: [['.rpm', `linux-${cpu}.rpm`]] };
    return { nome: 'Linux', arquivos: [[arm ? 'AppImage ARM64' : 'AppImage', `linux-${cpu}.AppImage`]] };
  }
  return null;
}

let arquiteturaDoNavegador = { architecture: '', bitness: '' };

function mostrarSugestao() {
  const { architecture, bitness } = arquiteturaDoNavegador;
  const sistema = detectarSistema(navigator.userAgent, architecture, bitness, navigator.maxTouchPoints);
  const en = document.documentElement.lang === 'en';
  const botao = document.getElementById('sugerido'), nota = document.getElementById('sugestao');
  // The links are the ones of the download section, so the version is written in one place.
  const links = [...document.querySelectorAll('#baixar .card a')];
  const achados = sistema ? sistema.arquivos.map(([rotulo, fim]) => [rotulo, links.find(a => a.href.includes(fim))]).filter(([, a]) => a) : [];
  document.querySelectorAll('#baixar .card').forEach(c => c.classList.toggle('seu', achados.some(([, a]) => c.contains(a))));
  if (!achados.length) {
    botao.textContent = en ? 'Download' : 'Baixar';
    botao.href = '#baixar';
    nota.hidden = true;
    return;
  }
  const [rotulo, link] = achados[0];
  botao.textContent = `${en ? 'Download for' : 'Baixar para'} ${sistema.nome} (${rotulo})`;
  botao.href = link.href;
  nota.textContent = (en ? 'Detected your system. ' : 'Detectamos o seu sistema. ');
  for (const [outroRotulo, outro] of achados.slice(1)) {
    const a = document.createElement('a');
    a.href = outro.href;
    a.textContent = `Mac ${outroRotulo}`;
    nota.append(a, ' · ');
  }
  const todas = document.createElement('a');
  todas.href = '#baixar';
  todas.textContent = en ? 'Other options' : 'Outras opções';
  nota.append(todas);
  nota.hidden = false;
}

// Chromium browsers can tell the processor apart (Apple Silicon or Intel, x86 or ARM).
navigator.userAgentData?.getHighEntropyValues(['architecture', 'bitness']).then(dados => {
  arquiteturaDoNavegador = dados;
  mostrarSugestao();
});
