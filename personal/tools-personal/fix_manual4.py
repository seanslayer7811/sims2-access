import sys
p = sys.argv[1]
t = open(p, encoding='utf-8').read()
old = "whether it has a house or is an empty lot (not said for community lots)"
new = "for a residential lot whether it has a house or is an empty lot"
print('replaced', t.count(old))
open(p, 'w', encoding='utf-8', newline='').write(t.replace(old, new))
