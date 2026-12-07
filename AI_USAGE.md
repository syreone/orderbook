# AI usage

I used AI for almost everything in this project, since everything was new to me except
C++. I used Claude in two ways: a chat window to plan each phase, review Claude Code's
plans and check results, and Claude Code in the terminal, which wrote the code, tests,
CI, recorder, benchmarks and docs. I did not write any of the code myself.

Most design options were proposed by AI, and I chose between them in the chat before
each phase started. My workflow for every phase was the same: settle the approach in
the chat, give Claude Code a prompt with those decisions written in, bring its plan
back to the chat for review, then review the PR and the measured results before merging.

**Where I chose not to use it:** nowhere in the build. Instead, I chose to spend most of
my own time on understanding the code the AI wrote rather than on producing more of it.
I read almost all of the core files (the decimal parser, the books, the sequencer, the
ladder and the live client), worked through them with the chat, and answered its
questions about them, so that I can explain and modify the code in a walkthrough.

**Where it led me wrong and I caught it:**
- The chat proposed rejecting any quantity that isn't a whole number of the symbol's
  step size. I tested that against the real LTCBTC recording first: 1,285 of
  1,717 snapshot levels would have been rejected, so the quantity unit was changed.

**Time:** about 16 hours in total, most of it spent reading and understanding the code.
