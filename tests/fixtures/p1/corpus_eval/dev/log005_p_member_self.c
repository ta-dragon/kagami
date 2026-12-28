struct cfg { int depth; int width; };

void copy_cfg(struct cfg *dst, const struct cfg *src)
{
    dst->depth = src->depth;
    dst->width = dst->width;
}
