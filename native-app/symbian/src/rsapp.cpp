// RetroSync native: entry point, application and document.
#include <eikstart.h>
#include "rsappui.h"

CApaDocument* CRsApplication::CreateDocumentL()
    {
    return new (ELeave) CRsDocument(*this);
    }

TUid CRsApplication::AppDllUid() const
    {
    return KUidRetroSyncNative;
    }

CEikAppUi* CRsDocument::CreateAppUiL()
    {
    return new (ELeave) CRsAppUi;
    }

LOCAL_C CApaApplication* NewApplication()
    {
    return new CRsApplication;
    }

GLDEF_C TInt E32Main()
    {
    return EikStart::RunApplication(NewApplication);
    }
