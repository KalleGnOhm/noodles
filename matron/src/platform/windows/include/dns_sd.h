/* no Bonjour advertising on Windows yet */
#pragma once
#include <stddef.h>
typedef void *DNSServiceRef;
#define DNSServiceRegister(...) 0
#define DNSServiceRefDeallocate(ref) ((void)(ref))
