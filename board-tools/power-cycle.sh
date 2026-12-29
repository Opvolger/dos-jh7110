#!/bin/bash
# Usage: board-tools/power-cycle.sh   (off, 60 s for the buffer of the power station, on)
D=$(dirname "$0"); "$D/power.sh" off; sleep 60; "$D/power.sh" on
