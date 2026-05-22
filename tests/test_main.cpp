void runBTreeTests();
void runIndexTests();
void runParserTests();
void runStorageTests();
void runDateTests();
void runExecutorTests();
void runConcurrencyTests();

int main()
{
  runBTreeTests();
  runIndexTests();
  runParserTests();
  runStorageTests();
  runDateTests();
  runExecutorTests();
  runConcurrencyTests();
  return 0;
}
