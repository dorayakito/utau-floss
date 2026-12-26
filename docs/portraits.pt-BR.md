# Retratos e ícones por cor de voz

O UTAU FLOSS pode trocar o ícone do cantor e o meio corpo atrás do piano roll conforme a cor de voz, ou o
prefixo e o sufixo, da nota que está tocando ou selecionada. A configuração fica em `portraits.yaml`, na
raiz do voicebank. O OpenUtau e o UTAU clássico ignoram esse arquivo.

## Pelo programa

1. Carregue o voicebank.
2. Abra **Exibir > Retrato do cantor > Retratos por cor de voz...** (ou "Salvar e definir retratos..." no
   mapa de cores de voz).
3. Em **Padrão**, escolha o ícone e o meio corpo de quando nenhuma regra vale.
4. Use **Uma regra por cor** e escolha as imagens de cada uma.
5. Salve. Imagens de fora do voicebank são copiadas para a pasta `portraits` dele.

No mesmo menu dá para escolher a transição (fade, deslizar, zoom, cortina ou nenhuma) ou desligar a troca.

## O arquivo

```yaml
version: 1
transparent_background: true   # recorta o fundo liso de imagens sem transparência (BMP)
default:
  icon: EDDIE V3.bmp
  portrait: retrato.bmp
rules:                          # vale a primeira regra que combinar
  - name: VML
    colors: [VML]
    icon: EDDIE V3 VML.bmp
    portrait: retrato2.bmp
  - name: English
    suffixes: [_EN]
    portrait: retrato3.bmp
```

- `colors`: nomes das cores de voz (os mesmos do `character.yaml`).
- `prefixes` e `suffixes`: do alias que a nota canta. O prefixo ou sufixo de tom do `prefix.map` é
  desconsiderado.
- Uma regra com cores e sufixos exige os dois. Uma regra sem nenhuma condição não vale para nada.
- Os caminhos são relativos à pasta do voicebank.
- PNG com transparência fica melhor que BMP.
