; Send each word of the output FIFO back through the input FIFO, plus STEP.
STEP = 1

echo:   WAIT OEMPTY == 0
        WAIT IFULL == 0
        SET  FIFO = FIFO + STEP
        JMP  echo
