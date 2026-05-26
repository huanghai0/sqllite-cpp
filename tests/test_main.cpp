void runBTreeTests();
void runIndexTests();
void runParserTests();
void runStorageTests();
void runDateTests();
void runExecutorTests();
void runConcurrencyTests();
void runConnectionTests();

int main()
{
  runBTreeTests();
  runIndexTests();
  runParserTests();
  runStorageTests();
  runDateTests();
  runExecutorTests();
  runConcurrencyTests();
  runConnectionTests();
  return 0;
}
