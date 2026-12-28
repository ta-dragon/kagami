int http_class(int kind)
{
    int code;
    switch (kind) {
    case 0:
        code = 200;
        break;
    case 1:
        code = 404;
        break;
    default:
        break;
    }
    return code;
}
