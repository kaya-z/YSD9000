#!/bin/sh
# build_soc_study.sh NAME CPU_V [ps0]: the Verilator model of the SoC with the RAM path of the board (fpga/sim soc_ps / soc_ps0) with another CPU source (the study)
#   -> build/fpga_study/soc_NAME[_ps0]/Vysd_soc
set -e
ROOT=/export/nas/archives/YSD9000/poc; R=$ROOT/fpga/rtl; SIM=$ROOT/fpga/sim
NAME=$1; CPU=$2; EX=; SUF=; [ "$3" = ps0 ] && { EX="-GCPU_PREFETCH=1'b0 -GRAM_SEQ=1'b0"; SUF=_ps0; }
SRC="$R/ysd_soc.v $CPU $R/ysd8001.v $R/ysd8002.v $R/ysd8004.v $R/ysd8003.v $R/ysd8003_spi.v $R/ysd8005.v $R/ysd8005_term.v $R/ysd8005_video.v $R/ysd8005_tmds.v $R/ysd8005_decode.v $R/ysd8005_glyph.v $R/ysd8005_xfer.v $R/psram_if.v $R/ysd_psram_arb.v $SIM/psram_model.v $SIM/soc_ps.v"
cd $ROOT
verilator --cc --exe --build -O2 --public-flat-rw -Wno-fatal -Wno-WIDTH -Wno-UNUSED -Wno-CASEINCOMPLETE -Wno-DECLFILENAME -Wno-PINCONNECTEMPTY -Wno-UNOPTFLAT \
  -I$R --top-module ysd_soc_ps --prefix Vysd_soc -GBAUD_RST=16\'d59 -GPERIOD_RST=32\'d40000 -GSD_SLOW_DIV=8\'d4 -GSD_FAST_DIV=8\'d0 -GCLK_HZ=32\'d4000000 -GROM_FOLD=1\'b0 \
  -GROM_FILE=\"build/fpga/bootrom_sim.mem\" -GFONT_FILE=\"fpga/rtl/ysd8005_font.hex\" $EX -Mdir build/fpga_study/soc_$NAME$SUF $SRC $SIM/tb_ps.cpp -o Vysd_soc > build/fpga_study/soc_$NAME$SUF.log 2>&1
