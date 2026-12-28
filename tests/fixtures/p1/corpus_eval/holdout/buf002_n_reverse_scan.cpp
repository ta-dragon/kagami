char last_word_start()
{
    const char text[] = "word";
    int i = 3;
    while (i > 0 && text[i] != ' ')
        --i;
    return text[i];
}
