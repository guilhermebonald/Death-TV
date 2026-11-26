#!/bin/bash
# Telas do DEATH TV no PC.
#
# Compila o src/ui_manager.cpp do firmware com a mesma biblioteca gráfica e as
# mesmas fontes do aparelho (M5GFX, já baixada pelo PlatformIO), troca o
# teclado, o cartão e a rede por imitações, percorre as telas com teclas
# roteirizadas e grava as imagens em preview/telas.
#
# Precisa de: g++ no PATH, Python com Pillow, e uma compilação do firmware
# feita antes (é ela que baixa a M5GFX para .pio/libdeps).
#
#   bash preview/sim/build.sh

SIM="$(cd "$(dirname "$0")" && pwd)"
PRJ="$(cd "$SIM/../.." && pwd)"
B="$PRJ/.pio/libdeps/cardputer-adv/M5GFX/src"
OBJ="$SIM/obj"
OUT="$SIM/out"
PNG="$PRJ/preview/telas"
INC="-I$SIM/inc -I$B -I$B/lgfx/v1 -I$B/lgfx/utility -I$PRJ/src"
FLAGS="-DLGFX_SDL -O1 -w"

[ -d "$B" ] || { echo "Falta a M5GFX em .pio/libdeps. Compile o firmware uma vez."; exit 1; }
mkdir -p "$OBJ" "$OUT" "$PNG"
fail=0

# compile <fonte> <compilador> <sempre|""> <opções>
compile() {
    out="$OBJ/$(basename "$1").o"
    if [ ! -f "$out" ] || [ "$1" -nt "$out" ] || [ "$3" = "sempre" ]; then
        echo "compila $(basename "$1")"
        "$2" $FLAGS $4 $INC -c "$1" -o "$out" || fail=1
    fi
}

# A biblioteca define todas as fontes em um arquivo só. Aqui entram o código
# dele e apenas as duas fontes com acento que a interface usa.
if [ ! -f "$OBJ/fonts_min.cpp" ]; then
    first=$(grep -n "U8g2font lgfxJapan" "$B/lgfx/v1/lgfx_fonts.cpp" | head -1 | cut -d: -f1)
    {
        head -n $((first - 1)) "$B/lgfx/v1/lgfx_fonts.cpp" | sed 's/\r$//'
        printf '    const U8g2font efontJA_12   = { lgfx_efont_ja_12   };\n'
        printf '    const U8g2font efontJA_16_b = { lgfx_efont_ja_16_b };\n  }\n }\n}\n'
    } > "$OBJ/fonts_min.cpp"
fi

compile "$B/lgfx/Fonts/efont/lgfx_efont_ja.c" gcc
for f in lgfx_miniz lgfx_pngle lgfx_qoi lgfx_tjpgd lgfx_qrcode; do compile "$B/lgfx/utility/$f.c" gcc; done
compile "$B/lgfx/v1/LGFXBase.cpp" g++ "" -std=gnu++17
compile "$B/lgfx/v1/lgfx_v1.cpp" g++ "" -std=gnu++17
compile "$OBJ/fonts_min.cpp" g++ "" -std=gnu++17
compile "$SIM/panel_min.cpp" g++ "" -std=gnu++17
compile "$SIM/plat.cpp" g++ sempre -std=gnu++17
compile "$SIM/stubs.cpp" g++ sempre -std=gnu++17
compile "$SIM/main.cpp" g++ sempre -std=gnu++17
compile "$PRJ/src/ui_manager.cpp" g++ sempre -std=gnu++17
[ $fail = 0 ] || { echo "ERRO na compilação"; exit 1; }
g++ "$OBJ"/*.o -o "$SIM/sim.exe" -static || { echo "ERRO na ligação"; exit 1; }

rm -f "$OUT"/*.bmp "$PNG"/*.png
"$SIM/sim.exe" "$OUT" > /dev/null || { echo "ERRO ao rodar"; exit 1; }
python "$SIM/sheet.py" "$OUT" "$PNG"
