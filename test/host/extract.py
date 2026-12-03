src=open(__import__('os').path.join(__import__('os').path.dirname(__file__),'../../main/altheon_main.c')).read()
def grab(name):
    i=src.find('static int '+name+'('); d=0; j=src.find('{',i)
    for k in range(j,len(src)):
        if src[k]=='{': d+=1
        elif src[k]=='}':
            d-=1
            if d==0: return src[i:k+1]
open(__import__('os').path.join(__import__('os').path.dirname(__file__),'unit/extracted_tools.inc'),'w').write('\n\n'.join(grab(n) for n in ['tool_switch_persona','tool_switch_language','tool_set_freespot']))
