import re, sys
p = sys.argv[1]
t = open(p, encoding='utf-8').read()
n0 = t.count('On any thing of the lot')
t2 = re.sub(r"On a door or window, in buy mode or with build mode(.)s hand: picks it\s+up and sells it, refunded\.",
            lambda m: "On any thing of the lot, in buy mode or with build mode" + m.group(1) + "s hand: picks it up and sells it, refunded.",
            t)
t2 = re.sub(r"Delete removes a door or window,", "Delete sells it (buy mode or build mode" + "’" + "s hand),", t2)
open(p, 'w', encoding='utf-8', newline='').write(t2)
print('before', n0, 'after', t2.count('On any thing of the lot'), 'find', t2.count('Delete sells it (buy mode'))
