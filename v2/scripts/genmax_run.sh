#!/bin/bash
# genmax_run.sh DATASET_ASCII SUP_FRACTION DENSE(0|1) OUT
# GenMax computes MINSUPPORT=(int)(SUP*N+0.5); the runner passes SUP=ceil(sigma*N)/N so MINSUPPORT=ceil(sigma*N), and checks it in the log.
# Converts the CID TID N items ascii file with Zaki's tposedb tools and runs GenMax.
# Prints GENMAX_CONVERT_SECONDS and GENMAX_MINING (GenMax's own "Total elapsed time").
set -e
A=$1; S=$2; D=$3; OUT=$4
T=${TPOSEDB:-$HOME/ext/tposedb}; G=${GENMAX:-$HOME/ext/genmax/genmax}   # Zaki tposedb tools and the GenMax binary
t0=$(date +%s.%N)
$T/makebin $A db.data >/dev/null
$T/getconf -i db -o db -a >/dev/null
$T/exttpose -i db -o db -l -s 0 -a 0 >/dev/null
t1=$(date +%s.%N)
if [ "$D" = 1 ]; then F="-d -l"; else F="-d"; fi
$G -i db $F -e 1 -s $S -o > $OUT
t2=$(date +%s.%N)
echo "GENMAX_CONVERT_SECONDS=$(echo "$t1 - $t0" | bc -l)"
echo "GENMAX_RUN_SECONDS=$(echo "$t2 - $t1" | bc -l)"
grep -o 'Total elapsed time [0-9.e+-]*' $OUT | sed 's/Total elapsed time /GENMAX_MINING_SECONDS=/'
rm -f db.data db.conf db.tpose db.idx
