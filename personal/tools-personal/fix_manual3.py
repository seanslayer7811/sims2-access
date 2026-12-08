import re, sys
p = sys.argv[1]
t = open(p, encoding='utf-8').read()
new, n = re.subn(r"\(apartments with their tenants\)\s+and\s+its size",
                 "(apartments with their tenants), whether it has a house (or, for a community lot, a building) or is an empty lot, and its size",
                 t)
open(p, 'w', encoding='utf-8', newline='').write(new)
print('replaced', n)
