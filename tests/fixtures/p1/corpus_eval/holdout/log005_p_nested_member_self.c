struct inner { int gain; };
struct outer { struct inner in; };

void retune(struct outer *o)
{
    o->in.gain = o->in.gain;
}
