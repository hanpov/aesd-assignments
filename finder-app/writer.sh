#!/bin/bash

if [ $# -lt 2 ]; then
    echo "missing arguments" >&2
    exit 1
fi

writefile=$1
writestr=$2

if ! mkdir -p "$(dirname "$writefile")"; then
    echo "could not create the directory for '$writefile'" >&2
    exit 1
fi

if ! printf '%s\n' "$writestr" > "$writefile"; then
    echo "could not create '$writefile'" >&2
    exit 1
fi
