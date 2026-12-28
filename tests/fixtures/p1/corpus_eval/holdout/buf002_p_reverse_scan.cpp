char last_word_start()
{
    const char text[] = "word";
    int i = 3;
    while (text[i] != ' ')
        --i;
    return text[i + 1];
}
