#!/usr/bin/env bash

# - copy some of the sub-bricks of the default stat file,
#   storing the history (command), and writing to a new 'f4.nii'
# - compare these nifti_image structs

if [ $# -lt 2 ]
then
echo Missing nifti tool and Binary directory name
exit 1
fi

NT=$1
DATA=$2
OUT_DATA=$(dirname ${DATA}) #Need to write to separate directory
cd ${OUT_DATA}

rm -fr ${DATA}/f4*

if ${NT} -keep_hist -cbl -infiles ${DATA}/stat0.nii'[178..$,0,1]' -prefix ${OUT_DATA}/f4
then
echo ""
else
echo "copy sub-bricks failed"
fi

if ${NT} -diff_nim -infiles ${DATA}/stat0.nii ${OUT_DATA}/f4.nii
then
echo diff failed '(no diffs found'
exit 1
else
echo diff succeeded
fi

# 2026.12.19  Select just a few bricks from 2^32 volumes so we can
# check large indices and strides without creating a multi-GiB image.
small="one-brick-$$.nii"
large="three-bricks-$$.nii"
repeated="repeated-$$.nii"
trap 'rm -f "$small" "$large" "$repeated"' EXIT
"$NT" -quiet -make_im -prefix "$small" || exit 1

# 2026.12.19  Check the header directly since reading it into a nifti_image
# would replace a zero time step with 1 and hide the error.
for input in "$small" MAKE_IM; do
    "$NT" -quiet -cbl -infiles "${input}[0,0]" -prefix "$repeated" || exit 1
    spacing=$("$NT" -quiet -disp_hdr -field pixdim -infiles "$repeated") || exit 1
    if ! echo "$spacing" | awk '{exit ($5 != 1)}'; then
        echo "unexpected pixdim after repeating a volume from $input: $spacing"
        exit 1
    fi
    rm -f "$repeated"
done

"$NT" -quiet -cbl -new_dim 5 1 1 1 65536 65536 0 0 \
      -infiles 'MAKE_IM[2147483648,0..$(4294967295)]' -prefix "$large" || exit 1

# 2026.12.19  The second selection needs a larger buffer than the first.
values=$("$NT" -quiet -disp_ci -1 -1 -1 -1 -1 -1 -1 \
               -infiles "$small" "$large") || exit 1
if [ "$values" != "0
0 0 0" ]; then
    echo "unexpected values from the selected bricks: $values"
    exit 1
fi

exit 0
