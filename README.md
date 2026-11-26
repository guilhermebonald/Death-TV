# DEATH TV

**Controle remoto infravermelho e por Wi-Fi para o M5Stack Cardputer ADV, com a interface em português.**

Versão 1.1.0. É uma variação do [META TV 1.1.10](https://github.com/Katiuxa/Meta-TV-IR/releases/tag/v1.1.10), de Katiuxa: o catálogo de códigos e os controles de rede vêm de lá. A interface, a navegação e as correções listadas no fim são desta versão.

O aparelho liga direto no controle da última TV usada. As teclas do Cardputer são as teclas da TV: não há um cursor para levar até o botão. O resto fica em cinco abas.

![Controle](preview/telas/07-controle-ir.png)

| Buscar | BF (Brute Force) | Rede |
| :---: | :---: | :---: |
| ![Buscar](preview/telas/04-buscar.png) | ![Brute Force](preview/telas/13-brute-force-rodando.png) | ![Rede](preview/telas/29-rede-acoes-da-tv.png) |

| Região | Marcas | Mais |
| :---: | :---: | :---: |
| ![Região](preview/telas/02-regiao-primeira-vez.png) | ![Marcas](preview/telas/17-marcas.png) | ![Mais](preview/telas/14-mais.png) |

As imagens são geradas no PC pelo próprio código da interface, com a mesma biblioteca gráfica e as mesmas fontes do aparelho: `bash preview/sim/build.sh` (precisa de `g++` e de Python com Pillow). Todas as telas estão em `preview/telas`.

---

## As abas

| Tecla | Aba | Para quê |
| :--- | :--- | :--- |
| `1` | **Controle** | O controle da TV escolhida, por infravermelho ou por Wi-Fi |
| `2` | **Buscar** | Descobrir a marca de uma TV desconhecida |
| `3` | **BF** | Brute Force: liga ou desliga as TVs por perto |
| `4` | **Rede** | Achar as TVs do Wi-Fi, controlar por rede e abrir um vídeo do YouTube |
| `5` | **Mais** | Salvos, marcas, região, som e ajuda |

`Tab` passa para a aba seguinte. A crase (`` ` ``) volta. `Ctrl+M` liga e desliga o som.

---

## Controle

| Tecla | Na TV |
| :--- | :--- |
| `;` `.` `,` `/` | Setas: cima, baixo, esquerda, direita |
| `OK` ou espaço | OK |
| `P` | Liga / desliga |
| `M` | Mudo |
| `F` | Fonte (entrada) |
| `H` | Menu |
| `X` | Voltar |
| `=` e `-` | Volume. Pode segurar |
| `N` e `B` | Canal seguinte e anterior |
| `S` | Guarda a TV nos salvos |

Com um controle Wi-Fi aberto, as mesmas teclas vão pela rede e o espaço manda só o OK por infravermelho, para aceitar um pedido que a TV mostre na tela.

---

## Buscar

Aponte para a TV e dispare uma marca de cada vez até ela reagir.

* `T` troca o sinal de teste: **Liga**, **Mudo** ou **Vol +**. Mudo e Vol + acham a marca sem desligar a tela.
* `OK` dispara a marca que está na tela. `,` e `/` trocam de marca.
* `A` percorre as marcas sozinho. Aperte `A` de novo quando a TV reagir e confira com `OK`.
* `G` leva a marca para a aba Controle. `S` guarda nos salvos.

O catálogo tem 121 controles de TV. As marcas brasileiras entram com códigos próprios: **Philco**, **AOC**, **Semp**, **Multilaser**, **Gradiente**, **CCE**, **Aiwa** e **Lenoxx**. **Britânia** usa os códigos da Philco, porque a mesma empresa fabrica as duas, e **Semp TCL** usa os da TCL. Nenhum banco público tem um controle com esses dois nomes.

A região (em **Mais**) encurta a lista: **Brasil**, Américas, Europa, Ásia, Japão, Oceania ou Todas. Brasil vem marcada na primeira vez que o aparelho liga. Em todas as regiões, as marcas vendidas no Brasil aparecem primeiro, também no modo automático (`A`) e na lista de marcas.

---

## Rede

* `OK` liga o Wi-Fi e mostra as redes. A senha é digitada uma vez e fica guardada no aparelho.
* A busca faz a pergunta padrão da rede (SSDP) e mostra as TVs que responderem. Não varre endereços IP.
* Em uma TV encontrada: **Controle Wi-Fi**, **Rickroll**, **Enviar vídeo** e **Controle IR**.
* O controle Wi-Fi funciona com Samsung, LG, Sony, Roku, Panasonic e Philips. A TV pode pedir para permitir ou mostrar um PIN.
* Enviar vídeo aceita o código de 11 caracteres ou um endereço `youtube.com`, `youtu.be`, Shorts, embed ou live. `X` apaga um link guardado, `E` edita.
* `R` procura de novo. `W` escolhe outra rede. A crase no começo da aba desliga o Wi-Fi.

Use nas suas TVs, ou com a permissão de quem é dono delas.

---

## BF (Brute Force)

![Brute Force](preview/telas/12-brute-force.png)

O Brute Force manda primeiro o código de liga de cada marca do catálogo na região (as brasileiras na frente), depois os 252 códigos do TV-B-Gone. Cada código vai uma vez só, e os repetidos são pulados: o liga/desliga é a mesma tecla, e um código repetido religaria a TV. A passada completa leva cerca de um minuto e meio. `OK` para no meio.

---

## Mais

* **Salvos:** até 8 TVs. `OK` usa no Controle, `Del` apaga.
* **Marcas:** o controle de uma marca do catálogo. `D` lê arquivos `.ir` (formato Flipper) da pasta `/ir` do cartão SD.
* **Região**, **Som** e **Ajuda**.

---

## Aparelho

* **Funciona em:** M5Stack Cardputer ADV (Stamp-S3A, ESP32-S3, 8 MB de flash, sem PSRAM).
* **Não funciona em:** Cardputer original (v1.0 / v1.1). O ADV não tem receptor de infravermelho, então esta versão só transmite.

---

## Compilar e gravar

```bash
pio run -e cardputer-adv
pio run -e cardputer-adv -t upload
```

A compilação escreve em `.pio/build/cardputer-adv/`:

* `firmware.factory.bin`: imagem completa, com bootloader. É a que o M5Burner grava. ESP32-S3, 8 MB, QIO, 80 MHz.
* `firmware.bin`: só o aplicativo, para o M5Launcher no cartão microSD.

A plataforma ESP32 do PlatformIO precisa de Python 3.10 a 3.13. Com um Python mais novo no sistema, use o `pio` que o PlatformIO instala no ambiente dele (`~/.platformio/penv`).

As tabelas `src/ir_tvbgone.inc` e `src/ir_brasil.inc` são geradas pelos scripts em `tools/`. As fontes de cada controle brasileiro estão em `tools/BRASIL_SOURCES.md`.

A senha do Wi-Fi é digitada no aparelho. O `wifi.txt` deste repositório é um preenchimento opcional vazio e não contém nenhuma senha.

---

## O que mudou em relação ao META TV 1.1.10

* **Interface nova.** Controle primeiro, cinco abas, textos em português com acentos, teclas diretas no lugar do cursor.
* **Endereço do YouTube.** O endereço em que a TV abre aplicativos vem na resposta da descrição dela, e agora é lido de lá.
* **A busca pergunta.** Envia a pergunta SSDP duas vezes, em vez de só esperar a TV se anunciar.
* **O Brute Force passa uma vez.** Uma segunda passada religava a TV que a primeira tinha desligado.
* **Região Brasil e marcas brasileiras primeiro.** Na busca, no modo automático, na lista de marcas e no Brute Force.
* **Aba própria para o Brute Force (BF)**, com os códigos de liga/desliga do TV-B-Gone (listas da América do Norte e da Europa) depois do catálogo.
* **Códigos NECext saem inteiros.** O segundo byte do comando era trocado pelo inverso do primeiro. Isso corrige o volume da Magnavox e os arquivos `NECext` do cartão SD.
* **A tela não trava.** Pareamento, teclas e pedidos à TV rodam em uma tarefa em segundo plano.

O aparelho liga e mostra a interface no Cardputer ADV. Os códigos novos ainda não foram testados em TVs de verdade.

**Licenças dos códigos.** As tabelas misturam fontes com licenças diferentes (CC BY-SA, AGPL, GPL e CC0). Antes de publicar ou vender este firmware, confira se essas licenças combinam com o uso que você pretende.

---

## Créditos dos códigos

* Catálogo: [Flipper-IRDB](https://github.com/Lucaslhm/Flipper-IRDB) e [probonopd/irdb](https://github.com/probonopd/irdb), como no META TV.
* Marcas brasileiras (`src/ir_brasil.inc`):
  * [arquivo de códigos do Logitech Harmony](https://github.com/pickysysadmin/logitech-harmony-ir-archive), CC0;
  * banco do Xiaomi Mi Remote, exportado por [ysard/mi_remote_database](https://github.com/ysard/mi_remote_database) (AGPL-3.0);
  * capturas do LIRC feitas por usuários brasileiros (GPL-2.0);
  * um upgrade JP1 do [hifiremote](https://www.hifiremote.com) (Multilaser);
  * um sketch de Arduino (MIT).

  Os controles de cada marca vêm na ordem de confiança das fontes. Na Philco, o padrão brasileiro (NEC, endereço 0x50) vem primeiro e é confirmado por quatro fontes independentes. Os modelos Philco dos EUA, que usam códigos Philips, vêm depois.
* Brute Force: códigos do **TV-B-Gone**, (c) Mitch Altman e Limor Fried 2009, versão para Arduino de Ken Shirriff ([Arduino-TV-B-Gone](https://github.com/shirriff/Arduino-TV-B-Gone)). Licença Creative Commons Atribuição-CompartilhaIgual 2.5. A tabela convertida está em `src/ir_tvbgone.inc` e segue a mesma licença. 18 códigos sem portadora (para aparelhos muito antigos) ficaram de fora, porque o emissor do Cardputer só trabalha com portadora.
