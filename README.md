# DEATH TV

**Controle remoto infravermelho e por Wi-Fi para o M5Stack Cardputer ADV, para TVs e ar-condicionado, com a interface em português.**

Versão 1.3.0. É uma variação do [META TV 1.1.10](https://github.com/Katiuxa/Meta-TV-IR/releases/tag/v1.1.10), de Katiuxa: o catálogo de códigos e os controles de rede vêm de lá. A interface, a navegação e as correções listadas no fim são desta versão.

O aparelho liga direto no controle da última TV usada. As teclas do Cardputer são as teclas da TV: não há um cursor para levar até o botão. O resto fica em seis abas.

![Controle](preview/telas/07-controle-ir.png)

| Buscar | BF (Brute Force) | Ar |
| :---: | :---: | :---: |
| ![Buscar](preview/telas/04-buscar.png) | ![Brute Force](preview/telas/13-brute-force-rodando.png) | ![Ar](preview/telas/15-ar-ligado.png) |

| Rede | Marcas | Mais |
| :---: | :---: | :---: |
| ![Rede](preview/telas/33-rede-acoes-da-tv.png) | ![Marcas](preview/telas/21-marcas.png) | ![Mais](preview/telas/18-mais.png) |

As imagens são geradas no PC pelo próprio código da interface, com a mesma biblioteca gráfica e as mesmas fontes do aparelho: `bash preview/sim/build.sh` (precisa de `g++` e de Python com Pillow). Todas as telas estão em `preview/telas`.

---

## As abas

| Tecla | Aba | Para quê |
| :--- | :--- | :--- |
| `1` | **Controle** | O controle infravermelho da TV escolhida |
| `2` | **Buscar** | Descobrir a marca de uma TV desconhecida |
| `3` | **BF** | Brute Force: liga ou desliga as TVs por perto |
| `4` | **Ar** | Controle de ar-condicionado |
| `5` | **Rede** | Achar as TVs do Wi-Fi, controlar por rede e abrir um vídeo do YouTube |
| `6` | **Mais** | Salvos, marcas, região, som e ajuda |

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

O controle Wi-Fi abre na aba **Rede**, usa as mesmas teclas desta tabela, o `Espaço` manda só o OK por infravermelho (para aceitar um pedido que a TV mostre na tela), a crase (`` ` ``) ou `Del` voltam para a TV escolhida e `1` abre o controle IR.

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
* Em uma TV com controle Wi-Fi suportado: **Controle Wi-Fi**, **Rickroll**, **Enviar vídeo** e **Controle IR**. Em TVs sem controle Wi-Fi suportado, a tela avisa que **Esta TV só aceita infravermelho** e oferece **Controle IR**, **Rickroll** e **Enviar vídeo**.
* O controle Wi-Fi funciona com:
  * **Samsung**, **LG**, **Sony**, **Roku**, **Panasonic** e **Philips** (protocolos próprios de rede local).
  * **Android TV / Google TV** (protocolo Remote v2 nas portas TLS `6467` e `6466`): **Android TV**, **Google TV**, **Chromecast com Google TV**, **NVIDIA Shield**, **Xiaomi**, **Skyworth** e TVs **TCL**, **Philco**, **AOC**, **Semp**, **Multilaser**, **Aiwa**, **Hisense**, **Sharp**, **Toshiba**, **JVC**, **Sony** e **Philips** com Android/Google TV (quando a marca também existe com Roku ou HTTP próprio, o aparelho testa qual porta responde).
  * No primeiro pareamento Android TV / Google TV, o aparelho gera e guarda um certificado RSA próprio e a TV exibe um PIN hexadecimal de 6 caracteres (`0-9`, `A-F`) para digitar no Cardputer; nas próximas conexões o pareamento já fica salvo.
* Enviar vídeo aceita o código de 11 caracteres ou um endereço `youtube.com`, `youtu.be`, Shorts, embed ou live. `X` apaga um link guardado, `E` edita.
* `R` procura de novo. `W` escolhe outra rede. A crase (`` ` ``) ou `Del` voltam um nível (em campos de texto, a crase volta e `Del` apaga um caractere; no começo da aba, ambos desligam o Wi-Fi). `Tab` e `1`–`6` trocam de aba.

Use nas suas TVs, ou com a permissão de quem é dono delas.

---

## BF (Brute Force)

![Brute Force](preview/telas/12-brute-force.png)

O Brute Force manda primeiro o código de liga de cada marca do catálogo na região (as brasileiras na frente), depois os 252 códigos do TV-B-Gone. Cada código vai uma vez só, e os repetidos são pulados: o liga/desliga é a mesma tecla, e um código repetido religaria a TV. A passada completa leva cerca de um minuto e meio. `OK` para no meio.

---

## Ar (ar-condicionado)

![Ar](preview/telas/16-ar-ajustes.png)

Como no controle do próprio ar, cada tecla manda o estado inteiro: ligado, modo, temperatura, ventilação e direção. O aparelho guarda o último ar usado.

| Tecla | No ar |
| :--- | :--- |
| `P` | Liga / desliga |
| `;` `.` ou `=` `-` | Temperatura, de 16 a 30 °C |
| `M` | Modo: frio, quente, auto, secar, ventilar |
| `V` | Ventilação: auto, baixa, média, alta |
| `D` | Direção do vento: fixa ou movendo |
| `,` `/` | Troca a marca |
| `OK` | Manda de novo |
| `A` | Busca: manda "liga, frio, 24 °C" em um protocolo de cada vez, a cada 2 segundos. Aperte `A` quando o ar apitar |

A lista começa pelas marcas vendidas no Brasil. Cada nome só aparece ligado a um protocolo quando um controle daquela marca foi capturado e decodificado nele (detalhes em `tools/BRASIL_AC.md`):

| Marca | Protocolo |
| :--- | :--- |
| Springer Midea, Elgin, Komeco | Coolix |
| LG Dual Inverter | LG2 (controle AKB75215403) |
| Samsung WindFree / Digital Inverter | Samsung |
| Consul | Whirlpool |
| Electrolux | Gree ou Electra |
| Philco | Mirage |
| Gree, Tosot, Trane | Gree |
| Agratto, TCL / Semp TCL | TCL |
| Midea (controles novos), Carrier | Midea |

Depois vêm Fujitsu, Daikin, Hitachi, Panasonic, Toshiba, Haier, Mitsubishi e outras, 72 entradas no total, de 65 protocolos da biblioteca IRremoteESP8266. Marcas sem captura pública (Britânia, EOS, Rheem, Brastemp) podem ser achadas com a busca `A`.

Os sinais foram conferidos no PC com as capturas dos controles: modo e temperatura batem em todas as marcas acima. Em algumas capturas a ventilação tem outro nome (o "baixa" do Springer capturado é, no protocolo, a ventilação automática). Testado num **Springer Midea** de verdade: liga, desliga e muda a temperatura. As outras marcas ainda não foram testadas em aparelhos.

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

* **Interface nova.** Controle primeiro, seis abas, textos em português com acentos, teclas diretas no lugar do cursor.
* **Endereço do YouTube.** O endereço em que a TV abre aplicativos vem na resposta da descrição dela, e agora é lido de lá.
* **A busca pergunta.** Envia a pergunta SSDP duas vezes, em vez de só esperar a TV se anunciar.
* **O Brute Force passa uma vez.** Uma segunda passada religava a TV que a primeira tinha desligado.
* **Região Brasil e marcas brasileiras primeiro.** Na busca, no modo automático, na lista de marcas e no Brute Force.
* **Aba Ar, para ar-condicionado**, com marcas brasileiras na frente e busca automática.
* **Aba própria para o Brute Force (BF)**, com os códigos de liga/desliga do TV-B-Gone (listas da América do Norte e da Europa) depois do catálogo.
* **Códigos NECext saem inteiros.** O segundo byte do comando era trocado pelo inverso do primeiro. Isso corrige o volume da Magnavox e os arquivos `NECext` do cartão SD.
* **A tela não trava.** Pareamento, teclas e pedidos à TV rodam em uma tarefa em segundo plano.
* **Controle Wi-Fi para Android TV e Google TV** (protocolo Remote v2, portas `6467` e `6466`), com pareamento por PIN que fica salvo no aparelho.
* **A aba Rede não prende mais.** A crase ou `Del` voltam um nível, `Tab` e `1`–`6` trocam de aba e o controle Wi-Fi continua dentro da Rede.

O aparelho liga e mostra a interface no Cardputer ADV. Os códigos novos ainda não foram testados em TVs de verdade, e o controle Android TV / Google TV também não.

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
