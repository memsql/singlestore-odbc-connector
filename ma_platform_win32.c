/************************************************************************************
   Copyright (C) 2014,2016 MariaDB Corporation AB
                 2021 SingleStore, Inc.

   This library is free software; you can redistribute it and/or
   modify it under the terms of the GNU Library General Public
   License as published by the Free Software Foundation; either
   version 2.1 of the License, or (at your option) any later version.
   
   This library is distributed in the hope that it will be useful,
   but WITHOUT ANY WARRANTY; without even the implied warranty of
   MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
   Library General Public License for more details.
   
   You should have received a copy of the GNU Library General Public
   License along with this library; if not see <http://www.gnu.org/licenses>
   or write to the Free Software Foundation, Inc., 
   51 Franklin St., Fifth Floor, Boston, MA 02110, USA
*************************************************************************************/


/* MariaDB ODBC driver Win32 specific helper functions */

/* NOTE If you change something in this program, please consider if other platform's version 
        of the function you are changing, needs to be changed accordingly */

#include "ma_odbc.h"
#include <pathcch.h>
#include <ws2tcpip.h>

extern Client_Charset utf8;
char LogFile[256];

char *strndup(const char *s, size_t n)
{
  char *res= NULL;

  if (s != NULL)
  {
    size_t len= MIN(strlen(s), n);
    res= (char*)malloc(len + 1);
    if (res != NULL)
    {
      memcpy(res, s, len);
      res[len]= '\0';
    }
  }

  return res;
}


const char* GetDefaultLogDir()
{
  const char *DefaultLogDir= "c:";
  char *tmp= getenv("USERPROFILE");
  if (tmp)
  {
    DefaultLogDir= tmp;
  }

  tmp= getenv("TMP");
  if (tmp)
  {
    DefaultLogDir= tmp;
  }

#ifdef MAODBC_UNICODEDRIVER
  _snprintf(LogFile, sizeof(LogFile), "%s\\SSODBCW.LOG", DefaultLogDir);
#else
  _snprintf(LogFile, sizeof(LogFile), "%s\\SSODBCA.LOG", DefaultLogDir);
#endif

  return LogFile;
}


/* Connection is needed to set custom error */
int DSNPrompt_Lookup(MADB_Prompt *prompt, const char * SetupLibName)
{
  if (!(prompt->LibraryHandle=(void*) LoadLibrary(SetupLibName)))
  {
    return MADB_PROMPT_COULDNT_LOAD;
  }
  if (!(prompt->Call= (PromptDSN)GetProcAddress((HMODULE)prompt->LibraryHandle, "DSNPrompt")))
  {
    return MADB_PROMPT_COULDNT_LOAD;
  }

  return SQL_SUCCESS;
}


int DSNPrompt_Free(MADB_Prompt *prompt)
{
  if (prompt->LibraryHandle != NULL)
  {
    FreeLibrary((HMODULE)prompt->LibraryHandle);
  }
  prompt->LibraryHandle= NULL;
  prompt->Call= NULL;

  return 0;
}


SQLWCHAR *MADB_ConvertToWchar(const char *Ptr, SQLLEN PtrLength, Client_Charset* cc)
{
  SQLWCHAR *WStr= NULL;
  int Length;

  if (!Ptr)
    return WStr;

  if (PtrLength == SQL_NTS)
    PtrLength= -1;

  if (!cc || !cc->CodePage)
    cc= &utf8;

  /* TODO: Check this
     In fact MultiByteToWideChar does not copy terminating character by default
     Thus +1 does not make sense
     "If the function succeeds and cchWideChar is 0, the return value is the required size,
      in characters, for the buffer indicated by lpWideCharStr...
      MultiByteToWideChar does not null-terminate an output string if the input string length
      is explicitly specified without a terminating null character. To null-terminate an output
      string for this function, the application should pass in -1 or explicitly count the
      terminating null character for the input string." */
  if ((Length= MultiByteToWideChar(cc->CodePage, 0, Ptr, (int)PtrLength, NULL, 0)))
    if ((WStr= (SQLWCHAR *)MADB_CALLOC(sizeof(SQLWCHAR) * Length + 1)))
      MultiByteToWideChar(cc->CodePage, 0, Ptr, (int)PtrLength, WStr, Length);
  return WStr;
}

  /* {{{ MADB_ConvertFromWChar
  Length gets number of written bytes including TN (if WstrCharLen == -1 or SQL_NTS or if WstrCharLen includes
  TN in the Wstr) */
char *MADB_ConvertFromWChar(const SQLWCHAR *Wstr, SQLINTEGER WstrCharLen, SQLULEN *Length/*Bytes*/, Client_Charset *cc, BOOL *Error)
{
  char *AscStr;
  int AscLen, AllocLen;
  
  if (Error)
    *Error= 0;

  if (cc == NULL || cc->CodePage < 1)
  {
    cc= &utf8;
  }

  if (WstrCharLen == SQL_NTS)
    WstrCharLen= -1;
  else if (WstrCharLen > 0) /* normalize the input string */
    WstrCharLen = SqlwcsLen(Wstr, WstrCharLen);

  AllocLen= AscLen= WideCharToMultiByte(cc->CodePage, 0, Wstr, WstrCharLen, NULL, 0, NULL, NULL);
  if (WstrCharLen != -1)
    ++AllocLen;
  
  if (!(AscStr = (char *)MADB_CALLOC(AllocLen)))
    return NULL;

  AscLen= WideCharToMultiByte(cc->CodePage,  0, Wstr, WstrCharLen, AscStr, AscLen, NULL, (cc->CodePage != CP_UTF8) ? Error : NULL);
  if (AscLen && WstrCharLen == -1)
    --AscLen;

  if (Length)
    *Length= (SQLINTEGER)AscLen;
  return AscStr;
}
/* }}} */

/* Required Length without or with TN(if IsNull is TRUE, or AnsiLength == -1 or SQL_NTS) is put to LenghtIndicator*/
int MADB_ConvertAnsi2Unicode(Client_Charset *cc, const char *AnsiString, SQLLEN AnsiLength,
                             SQLWCHAR *UnicodeString, SQLLEN UnicodeLength, 
                             SQLLEN *LengthIndicator, BOOL IsNull, MADB_Error *Error)
{
  SQLLEN    RequiredLength;
  SQLWCHAR *Tmp= UnicodeString;

  if (LengthIndicator)
    *LengthIndicator= 0;

  if (Error)
    MADB_CLEAR_ERROR(Error);

  if (!AnsiLength || UnicodeLength < 0)
  {
    if (Error)
      MADB_SetError(Error, MADB_ERR_HY090, NULL, 0);
    return 1;
  }

  if (AnsiLength == SQL_NTS || AnsiLength == -1)
    IsNull= 1;

  if (!UnicodeLength)
  {
    // Return buffer is empty
    // Get WideChar length if needed and return
    if (LengthIndicator) {
      RequiredLength= MultiByteToWideChar(cc->CodePage, 0, AnsiString, IsNull ? -1 : (int)AnsiLength, NULL, 0);
      if (RequiredLength < 1)
      {
        if (Error)
          MADB_SetError(Error, MADB_ERR_HY000, "Ansi to Unicode conversion error occurred", GetLastError());
        return 1;
      }

      // Set LengthIndicator
      *LengthIndicator= RequiredLength - IsNull;
    }
    return 0;
  }

  RequiredLength= MultiByteToWideChar(cc->CodePage, 0, AnsiString, IsNull ? -1 : (int)AnsiLength, Tmp, (int)UnicodeLength);
  if (RequiredLength < 1 && GetLastError() == ERROR_INSUFFICIENT_BUFFER) {
    // Buffer is too small

    RequiredLength= MultiByteToWideChar(cc->CodePage, 0, AnsiString, IsNull ? -1 : (int)AnsiLength, NULL, 0);

    // Set LengthIndicator
    if (LengthIndicator)
      *LengthIndicator= RequiredLength - IsNull;

    Tmp= (SQLWCHAR *)malloc(RequiredLength * sizeof(SQLWCHAR));

    RequiredLength= MultiByteToWideChar(cc->CodePage, 0, AnsiString, IsNull ? -1 : (int)AnsiLength, Tmp, (int)RequiredLength);
    if (RequiredLength < 1)
    {
      if (Error)
        MADB_SetError(Error, MADB_ERR_HY000, "Ansi to Unicode conversion error occurred", GetLastError());
      free(Tmp);
      return 1;
    }

    wcsncpy(UnicodeString, L"", 1);
    wcsncat(UnicodeString, Tmp, UnicodeLength- 1);
    free(Tmp);
    if (Error)
      MADB_SetError(Error, MADB_ERR_01004, NULL, 0);
  } else if (RequiredLength < 1)
  {
    // Conversion error occurred
    if (Error)
      MADB_SetError(Error, MADB_ERR_HY000, "Ansi to Unicode conversion error occurred", GetLastError());
    return 1;
  } else {
    // Successfully converted string
    // Set LengthIndicator
    if (LengthIndicator)
      *LengthIndicator= RequiredLength - IsNull;
  }
}

/* Returns required length for result string with(if dest and dest length are provided)
   or without terminating NULL(otherwise). If cc is NULL, or not initialized(CodePage is 0),
   then simply SrcLength is returned. 
   If Dest is not NULL, and DestLenth is 0, then error */
SQLLEN MADB_SetString(Client_Charset* cc, void *Dest, SQLULEN DestLength,
                      const char *Src, SQLLEN SrcLength/*bytes*/, MADB_Error *Error)
{
  char  *p= (char *)Dest;
  SQLLEN Length= 0;

  if (SrcLength == SQL_NTS)
  {
    if (Src != NULL)
    {
      SrcLength= strlen(Src);
    }
    else
    {
      SrcLength= 0;
    }
  }

  /* Not enough space */
  if (!DestLength || !Dest)
  {
    if (Dest)
      MADB_SetError(Error, MADB_ERR_01004, NULL, 0);
    if (!cc || !cc->CodePage)
      return SrcLength;
    else
    {
      Length= MultiByteToWideChar(cc->CodePage, 0, Src, (int)SrcLength, NULL, 0);
      return Length;
    }
  }

  if (!Src || !strlen(Src) || !SrcLength)
  {
    memset(p, 0, cc && cc->CodePage ? sizeof(SQLWCHAR) : sizeof(SQLCHAR));
    return 0;
  }

  if (!cc || !cc->CodePage)
  {
    strncpy_s((char *)Dest, DestLength, Src ? Src : "", _TRUNCATE);
    if (Error && (SQLULEN)SrcLength >= DestLength)
      MADB_SetError(Error, MADB_ERR_01004, NULL, 0);
    return SrcLength;
  }
  else
  {
    MADB_ConvertAnsi2Unicode(cc, Src, -1, (SQLWCHAR *)Dest, DestLength, &Length, 1, Error);
    return Length;
  }
}


int GetSourceAnsiCs(Client_Charset *cc)
{
  cc->CodePage= GetACP();

  /* We don't need cs_info for this */
  return cc->CodePage;
}

BOOL MADB_DirectoryExists(const char *Path)
{
  DWORD FileAttributes = GetFileAttributes(Path);

  return (FileAttributes != INVALID_FILE_ATTRIBUTES) && (FileAttributes & FILE_ATTRIBUTE_DIRECTORY);
}

char* MADB_GetDefaultPluginsDir(char* Buffer, size_t Size)
{
  HMODULE hModule = GetModuleHandle(MADB_DRIVER_NAME);
  wchar_t wOurLocation[_MAX_PATH];
  const char *PluginsSubDirName= "\\"MADB_DEFAULT_PLUGINS_SUBDIR;
  HRESULT hr;

  memset(Buffer, 0, Size);
  GetModuleFileNameW(hModule, wOurLocation, _MAX_PATH);
  hr= PathCchRemoveFileSpec(wOurLocation, _MAX_PATH);

  WideCharToMultiByte(GetACP(), 0, wOurLocation, -1, Buffer, (int)Size, NULL, NULL);
  if (strlen(Buffer) < Size - strlen(PluginsSubDirName))
  {
    strcpy(Buffer + strlen(Buffer), PluginsSubDirName);

    if (MADB_DirectoryExists(Buffer) != FALSE)
    {
      return Buffer;
    }
  }
  return NULL;
}

/* {{{ MADB_DSN_PossibleConnect() */
BOOL MADB_DSN_PossibleConnect(MADB_Dsn *Dsn)
{
  return Dsn->ServerName && (Dsn->IsNamedPipe || Dsn->Port > 0);
}
/* }}} */

BOOL MADB_GetOsUser(char *Buffer, size_t Size)
{
  DWORD len;

  if (!Buffer || Size == 0)
  {
    return FALSE;
  }

  Buffer[0] = '\0';
  len = (DWORD)Size;

  if (GetUserNameA(Buffer, &len) && Buffer[0] != '\0')
  {
    return TRUE;
  }

  {
    const char *user = getenv("USERNAME");
    if (user && user[0])
    {
      _snprintf(Buffer, Size, "%s", user);
      Buffer[Size - 1] = '\0';
      return TRUE;
    }
  }

  return FALSE;
}

BOOL MADB_GetClientIp(const char *Host, unsigned int Port, const char *BindAddress, char *Buffer, size_t Size)
{
  struct addrinfo hints, *res = NULL, *bind_res = NULL, *rp = NULL;
  char port_str[16];
  BOOL found = FALSE;
  const DWORD timeout_ms = 2000;

  if (!Host || !Host[0] || !Buffer || Size == 0)
  {
    return FALSE;
  }

  Buffer[0] = '\0';
  _snprintf(port_str, sizeof(port_str), "%u", Port ? Port : 3306);

  memset(&hints, 0, sizeof(hints));
  hints.ai_family = AF_UNSPEC;
  hints.ai_socktype = SOCK_STREAM;
  hints.ai_protocol = IPPROTO_TCP;

  if (BindAddress && BindAddress[0])
  {
    struct addrinfo bhints;
    memset(&bhints, 0, sizeof(bhints));
    bhints.ai_family = AF_UNSPEC;
    bhints.ai_socktype = SOCK_STREAM;
    bhints.ai_protocol = IPPROTO_TCP;
    if (getaddrinfo(BindAddress, NULL, &bhints, &bind_res) != 0)
    {
      bind_res = NULL;
    }
  }

  if (getaddrinfo(Host, port_str, &hints, &res) != 0)
  {
    if (bind_res)
    {
      freeaddrinfo(bind_res);
    }
    return FALSE;
  }

  for (rp = res; rp != NULL; rp = rp->ai_next)
  {
    SOCKET sock = socket(rp->ai_family, rp->ai_socktype, rp->ai_protocol);
    u_long nonblock = 1;
    int rc;

    if (sock == INVALID_SOCKET)
    {
      continue;
    }

    if (bind_res)
    {
      struct addrinfo *brp;
      int bound = 0;
      for (brp = bind_res; brp != NULL; brp = brp->ai_next)
      {
        if (brp->ai_family != rp->ai_family)
        {
          continue;
        }
        if (bind(sock, brp->ai_addr, (int)brp->ai_addrlen) == 0)
        {
          bound = 1;
          break;
        }
      }
      if (!bound)
      {
        closesocket(sock);
        continue;
      }
    }

    ioctlsocket(sock, FIONBIO, &nonblock);
    rc = connect(sock, rp->ai_addr, (int)rp->ai_addrlen);
    if (rc != 0)
    {
      int wsa_err = WSAGetLastError();
      if (wsa_err != WSAEWOULDBLOCK && wsa_err != WSAEINPROGRESS)
      {
        closesocket(sock);
        continue;
      }

      {
        fd_set wset;
        struct timeval tv;
        int so_error = 0;
        int err_len = sizeof(so_error);

        FD_ZERO(&wset);
        FD_SET(sock, &wset);
        tv.tv_sec = (long)(timeout_ms / 1000);
        tv.tv_usec = (long)((timeout_ms % 1000) * 1000);
        if (select(0, NULL, &wset, NULL, &tv) <= 0 ||
            getsockopt(sock, SOL_SOCKET, SO_ERROR, (char *)&so_error, &err_len) == SOCKET_ERROR ||
            so_error != 0)
        {
          closesocket(sock);
          continue;
        }
      }
    }

    {
      struct sockaddr_storage local_addr;
      int addr_len = sizeof(local_addr);
      if (getsockname(sock, (struct sockaddr *)&local_addr, &addr_len) == 0)
      {
        const void *addr_ptr = NULL;
        if (local_addr.ss_family == AF_INET)
        {
          addr_ptr = &((struct sockaddr_in *)&local_addr)->sin_addr;
        }
        else if (local_addr.ss_family == AF_INET6)
        {
          addr_ptr = &((struct sockaddr_in6 *)&local_addr)->sin6_addr;
        }

        if (addr_ptr && inet_ntop(local_addr.ss_family, addr_ptr, Buffer, Size) != NULL && Buffer[0] != '\0')
        {
          found = TRUE;
        }
      }
    }

    closesocket(sock);
    if (found)
    {
      break;
    }
  }

  freeaddrinfo(res);
  if (bind_res)
  {
    freeaddrinfo(bind_res);
  }
  return found;
}

