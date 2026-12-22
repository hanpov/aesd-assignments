#!/bin/bash

if [ $# -lt 2 ]; then
    echo "missing arguments" >&2
    exit 1
fi

dir=$1
searchstr=$2

if [ ! -d "$dir" ]; then
    echo "Error: '$dir' is not a directory" >&2
    exit 1
fi

numfiles=$(find "$dir/" -type f | wc -l)
numlines=$(grep -rhaF -- "$searchstr" "$dir/" | wc -l)

echo "The number of files are $numfiles and the number of matching lines are $numlines"
