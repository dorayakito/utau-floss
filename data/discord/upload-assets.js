// Cole no Console (F12) do Chrome, em discord.com/developers/applications/<ID>/...
//
// Na página "Rich Presence" (Art Assets): ao rodar, escolha os 4 PNGs (utau_floss, editing, playing,
// exporting). O nome de cada asset é o nome do arquivo sem ".png", que é o que o programa pede.
// Na página "General Information" (App Icon): escolha só o utau_floss.png.
// Depois do envio, clique em "Save Changes" na própria página.
//
// O script só preenche o campo de arquivo da página, como se você tivesse arrastado as imagens.
// Não lê o seu login, não chama a API do Discord e não envia nada para outro lugar.
(async () => {
  const log = (...a) => console.log('%c[UTAU FLOSS]', 'color:#F2A6B8;font-weight:bold', ...a);
  const WANTED = ['utau_floss', 'editing', 'playing', 'exporting'];

  // 1. Você escolhe os arquivos (o Chrome não deixa uma página ler o disco sem isso).
  const picker = document.createElement('input');
  picker.type = 'file';
  picker.accept = 'image/png';
  picker.multiple = true;
  const files = await new Promise((resolve) => {
    picker.addEventListener('change', () => resolve([...picker.files]), { once: true });
    picker.addEventListener('cancel', () => resolve([]), { once: true });
    picker.click();
  });
  if (!files.length) return log('Nenhum arquivo escolhido.');

  const bad = files.filter((f) => !WANTED.includes(f.name.replace(/\.png$/i, '')));
  if (bad.length) return log('Nome fora do esperado:', bad.map((f) => f.name), '— use', WANTED.map((n) => n + '.png').join(', '));

  // 2. Acha onde a página recebe imagens.
  const transfer = new DataTransfer();
  files.forEach((f) => transfer.items.add(f));

  const inputs = [...document.querySelectorAll('input[type=file]')];
  log(inputs.length, 'campo(s) de arquivo na página.');
  let target = inputs.find((i) => i.multiple) || inputs[0];
  if (target && !target.multiple && files.length > 1) {
    // Um campo de um arquivo só é o App Icon: vai o utau_floss.png, o resto fica para a aba Art Assets.
    const icon = files.find((f) => f.name.toLowerCase() === 'utau_floss.png');
    if (!icon) return log('Esta página aceita um arquivo por vez (App Icon). Escolha também o utau_floss.png.');
    transfer.items.clear();
    transfer.items.add(icon);
    log('Campo de um arquivo só (App Icon): enviando apenas', icon.name);
  }

  if (target) {
    target.files = transfer.files;
    target.dispatchEvent(new Event('input', { bubbles: true }));
    target.dispatchEvent(new Event('change', { bubbles: true }));
    log('Enviado pelo campo de arquivo:', [...transfer.files].map((f) => f.name));
  } else {
    // Sem campo na página: solta as imagens na área de upload.
    const zone = [...document.querySelectorAll('div,section,label')]
      .filter((el) => /drag|drop|upload|add image|arraste/i.test(el.textContent) && el.textContent.length < 200)
      .sort((a, b) => a.textContent.length - b.textContent.length)[0];
    if (!zone) return log('Não achei onde enviar. Abra a aba "Rich Presence > Art Assets" (ou "General Information") e rode de novo.');
    for (const type of ['dragenter', 'dragover', 'drop']) {
      zone.dispatchEvent(new DragEvent(type, { bubbles: true, cancelable: true, dataTransfer: transfer }));
    }
    log('Soltei as imagens na área:', zone);
  }

  // 3. Confere o que a página mostrou.
  await new Promise((r) => setTimeout(r, 2500));
  const shown = WANTED.filter((n) => document.body.textContent.includes(n));
  log('Aparecem na página:', shown.join(', ') || '(nenhum ainda)');
  log('Agora clique em "Save Changes". Aviso: o Discord leva alguns minutos para mostrar as imagens novas no perfil.');
})();
