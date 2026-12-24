/*
 * FtpServer Arduino, esp8266 and esp32 library for Ftp Server
 * Derived form Jean-Michel Gallego version
 *
 * AUTHOR:  Renzo Mischianti
 *
 * https://www.mischianti.org/2020/02/08/ftp-server-on-esp8266-and-esp32
 *
 *
 * Use Ethernet library
 * 
 * Commands implemented: 
 *   USER, PASS, AUTH (AUTH only return 'not implemented' code)
 *   CDUP, CWD, PWD, QUIT, NOOP
 *   MODE, PASV, PORT, STRU, TYPE
 *   ABOR, DELE, LIST, NLST, MLST, MLSD
 *   APPE, RETR, STOR
 *   MKD,  RMD
 *   RNTO, RNFR
 *   MDTM, MFMT
 *   FEAT, SIZE
 *   SITE FREE
 *   SYST
 *   HELP
 *
 * Tested with those clients:
 *   under Windows:
 *     FTP Rush
 *     Filezilla
 *     WinSCP
 *     NcFTP, ncftpget, ncftpput
 *     Firefox
 *     command line ftp.exe
 *   under Ubuntu:
 *     gFTP
 *     Filezilla
 *     NcFTP, ncftpget, ncftpput
 *     lftp
 *     ftp
 *     Firefox
 *   under Android:
 *     AndFTP
 *     FTP Express
 *     Firefox
 *   with a second Arduino and sketch of SurferTim at
 *     http://playground.arduino.cc/Code/FTP
 * 
 */

#include <FtpServer.h>
#if STORAGE_TYPE == STORAGE_SD_MMC
#include "ff.h"           // f_getfree: SD_MMC's size, both figures in one read
#endif
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

// Network classes of the ESP cores (WiFiServer/WiFiClient): hasClient() exists
// and connect() blocks until it succeeds or its own timeout expires.
#if (defined(ESP32) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP32 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP32_ETH || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC)) || \
    (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC))
  #define FTP_ESP_NETWORK_CLASSES 1
#else
  #define FTP_ESP_NETWORK_CLASSES 0
#endif

#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
template <typename S>
static auto wifiNinaAccept(S &srv, int) -> decltype(srv.accept()) {
	return srv.accept();
}
template <typename S>
static FTP_CLIENT_NETWORK_CLASS wifiNinaAccept(S &srv, long) {
	return srv.available();
}
#endif

// Implementations for 8.3 helpers (only for SD on AVR)
#if (STORAGE_TYPE == STORAGE_SD)
#if defined(__AVR__)
static bool is8dot3(const char* fullPath) {
    if (fullPath == nullptr) return false;
    const char* base = strrchr(fullPath, '/');
    base = base ? base + 1 : fullPath;
    if (*base == '\0') return false;
    const char* dot = strrchr(base, '.');
    size_t nameLen = dot ? (size_t)(dot - base) : strlen(base);
    size_t extLen = dot ? strlen(dot + 1) : 0;
    if (nameLen == 0 || nameLen > 8 || extLen > 3) return false;
    for (size_t i = 0; i < nameLen; ++i) {
        char c = base[i];
        if (c == ' ' || c == '\0' || c == '/') return false;
        if (!(isalnum((unsigned char)c) || strchr("-_!#$%&'()@^`{}~", c))) return false;
    }
    for (size_t i = 0; i < extLen; ++i) {
        char c = dot[1 + i];
        if (!(isalnum((unsigned char)c) || strchr("-_!#$%&'()@^`{}~", c))) return false;
    }
    return true;
}

#ifdef FTP_SD_TRUNCATE_8_3
static void truncateTo8dot3(char* dest, const char* fullPath) {
    if (fullPath == nullptr || dest == nullptr) return;
    char tmp[FTP_CWD_SIZE];
    strncpy(tmp, fullPath, FTP_CWD_SIZE - 1);
    tmp[FTP_CWD_SIZE - 1] = '\0';

    char* lastSlash = strrchr(tmp, '/');
    char dir[FTP_CWD_SIZE];
    char name[FTP_CWD_SIZE];
    if (lastSlash) {
        size_t dirLen = (size_t)(lastSlash - tmp) + 1; // include '/'
        if (dirLen >= FTP_CWD_SIZE) dirLen = FTP_CWD_SIZE - 1;
        strncpy(dir, tmp, dirLen);
        dir[dirLen] = '\0';
        strncpy(name, lastSlash + 1, FTP_CWD_SIZE - 1);
        name[FTP_CWD_SIZE - 1] = '\0';
    } else {
        dir[0] = '\0';
        strncpy(name, tmp, FTP_CWD_SIZE - 1);
        name[FTP_CWD_SIZE - 1] = '\0';
    }

    char* dot = strrchr(name, '.');
    char base[9] = {0};
    char ext[4] = {0};
    if (dot) {
        size_t nlen = (size_t)(dot - name);
        size_t bi = 0;
        for (size_t i = 0; i < nlen && bi < 8; ++i) {
            char c = name[i];
            if (isalnum((unsigned char)c)) base[bi++] = toupper((unsigned char)c);
            else base[bi++] = '_';
        }
        base[bi] = '\0';
        size_t ei = 0;
        size_t elen = strlen(dot + 1);
        for (size_t i = 0; i < elen && ei < 3; ++i) {
            char c = dot[1 + i];
            if (isalnum((unsigned char)c)) ext[ei++] = toupper((unsigned char)c);
            else ext[ei++] = '_';
        }
        ext[ei] = '\0';
    } else {
        size_t bi = 0;
        for (size_t i = 0; i < strlen(name) && bi < 8; ++i) {
            char c = name[i];
            if (isalnum((unsigned char)c)) base[bi++] = toupper((unsigned char)c);
            else base[bi++] = '_';
        }
        base[bi] = '\0';
    }

    if (ext[0])
        snprintf(dest, FTP_CWD_SIZE, "%s%s.%s", dir, base, ext);
    else
        snprintf(dest, FTP_CWD_SIZE, "%s%s", dir, base);
}
#endif // FTP_SD_TRUNCATE_8_3

#endif
#endif

FtpServer::FtpServer( uint16_t _cmdPort, uint16_t _pasvPort )
         : ftpServer( _cmdPort ), dataServer( _pasvPort )
{
  cmdPort = _cmdPort;
  pasvPort = _pasvPort;

  millisDelay = 0;
  nbMatch = 0;
  iCL = 0;

#ifdef DYNAMIC_TRANSFER_BUFFER
#if defined(ESP32) || defined(ESP8266)
	size_t free_ram = ESP.getFreeHeap();
	// Use 1/4 of free RAM, with a max of 4096 and a min of 512
	ftp_buf_size = free_ram / 4;
	if (ftp_buf_size > 4096) ftp_buf_size = 4096;
	if (ftp_buf_size < 512) ftp_buf_size = 512;
#else
	// Fallback for other platforms
	ftp_buf_size = FTP_BUF_SIZE;
#endif
	// Initialize pointer and flag; actual allocation done in begin()
	buf = nullptr;
	bufIsMalloced = false;
#endif
  iniVariables();
}

// DESTRUCTOR
FtpServer::~FtpServer()
{
#ifdef DYNAMIC_TRANSFER_BUFFER
	if (bufIsMalloced && buf != nullptr) {
		::free(buf); // free only if we allocated it
		buf = nullptr;
		bufIsMalloced = false;
	}
#endif
}

void FtpServer::begin( const char * _user, const char * _pass, const char * _welcomeMessage )
{
    // Debug output for network and storage type
    DEBUG_PRINTLN(F("Initializing FTP server..."));
    DEBUG_PRINT(F("Network Type: "));
    #if FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC
        DEBUG_PRINTLN(F("ESP8266 Async"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266
        DEBUG_PRINTLN(F("ESP8266 Standard"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242
        DEBUG_PRINTLN(F("ESP8266 Pre-2.4.2"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_ESP32
        DEBUG_PRINTLN(F("ESP32 WiFi"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_ESP32_ETH
        DEBUG_PRINTLN(F("ESP32 Ethernet"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA
        DEBUG_PRINTLN(F("WiFiNINA"));
        {
            String fv = WiFi.firmwareVersion();
            DEBUG_PRINT(F("WiFiNINA Firmware: "));
            DEBUG_PRINTLN(fv);
            if (fv < "1.5.0") {
                DEBUG_PRINTER.println(F("WARNING: WiFiNINA firmware < 1.5.0 detected! Please upgrade NINA firmware (>= 1.5.0) for WiFiServer::accept() FTP support."));
            }
        }
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiS3
        DEBUG_PRINTLN(F("WiFiS3 (UNO R4 WiFi)"));
    #elif FTP_SERVER_NETWORK_TYPE == NETWORK_SEEED_RTL8720DN
        DEBUG_PRINTLN(F("Seeed RTL8720DN"));
    #else
        DEBUG_PRINTLN(F("Unknown Network Type"));
    #endif

    DEBUG_PRINT(F("Storage Type: "));
    #if STORAGE_TYPE == STORAGE_SPIFFS
        DEBUG_PRINTLN(F("SPIFFS"));
    #elif STORAGE_TYPE == STORAGE_FFAT
        DEBUG_PRINTLN(F("FFAT"));
    #elif STORAGE_TYPE == STORAGE_LITTLEFS
        DEBUG_PRINTLN(F("LITTLEFS"));
    #elif STORAGE_TYPE == STORAGE_SD
        DEBUG_PRINTLN(F("SD"));
    #elif STORAGE_TYPE == STORAGE_SD_MMC
        DEBUG_PRINTLN(F("SD_MMC"));
    #elif STORAGE_TYPE == STORAGE_SEEED_SD
        DEBUG_PRINTLN(F("Seeed SD"));
    #elif STORAGE_TYPE == STORAGE_SDFAT1
        DEBUG_PRINTLN(F("SdFat1"));
    #elif STORAGE_TYPE == STORAGE_SDFAT2
        DEBUG_PRINTLN(F("SdFat2"));
    #elif STORAGE_TYPE == STORAGE_SPIFM
        DEBUG_PRINTLN(F("SPI Flash Memory"));
    #elif STORAGE_TYPE == STORAGE_FATFS
        DEBUG_PRINTLN(F("FATFS"));
    #else
        DEBUG_PRINTLN(F("Unknown Storage Type"));
    #endif

	if ( strcmp( _user, "anonymous" ) != 0) {
		DEBUG_PRINTLN(F("NOT ANONYMOUS"));
		DEBUG_PRINTLN(_user);
		this->anonymousConnection = false; // needed to reset after end of anonymnous and begin of not anonymous
	}
  // Tells the ftp server to begin listening for incoming connection
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
  if (ftpServer.status() == CLOSED) {
    ftpServer.begin();
  }
#else
  ftpServer.begin();
#endif
  #if (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242)) || defined(ARDUINO_ARCH_RP2040) || FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_SEEED_RTL8720DN
  ftpServer.setNoDelay( true );
  #endif
//  localIp = _localIP == FTP_NULLIP() || (uint32_t) _localIP == 0 ? NET_CLASS.localIP() : _localIP ;
  localIp = NET_CLASS.localIP(); //_localIP == FTP_NULLIP() || (uint32_t) _localIP == 0 ? NET_CLASS.localIP() : _localIP ;
//  strcpy( user, FTP_USER );
//  strcpy( pass, FTP_PASS );
  if( strlen( _user ) > 0 && strlen( _user ) < FTP_CRED_SIZE ) {
    //strcpy( user, _user );
	  this->user = _user;
  }
  if( strlen( _pass ) > 0 && strlen( _pass ) < FTP_CRED_SIZE ) {
//    strcpy( pass, _pass );
	  this->pass = _pass;
  }
//  strcpy(_welcomeMessage, welcomeMessage);

  this->welcomeMessage = _welcomeMessage;

#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
  if (dataServer.status() == CLOSED) {
    dataServer.begin();
  }
#else
  dataServer.begin();
#endif
#if (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242)) || defined(ARDUINO_ARCH_RP2040) || FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_SEEED_RTL8720DN
  dataServer.setNoDelay( true );
#endif

  millisDelay = 0;
  cmdStage = FTP_Stop;
  iniVariables();

#ifdef DYNAMIC_TRANSFER_BUFFER
  // Try to allocate the dynamic buffer here. If allocation fails (common on AVR) fall back to the small static buffer.
  if (buf == nullptr) {
		// Try malloc with the size determined in ctor
		uint8_t* tmp = (uint8_t*) ::malloc(ftp_buf_size);
		if (tmp != nullptr) {
			buf = tmp;
			bufIsMalloced = true;
			DEBUG_PRINT(F("Allocated dynamic transfer buffer: "));
			DEBUG_PRINTLN(ftp_buf_size);
		} else {
			// Allocation failed - use fallback buffer
			buf = fallbackBuf;
			bufIsMalloced = false;
			DEBUG_PRINTLN(F("Warning: dynamic buffer allocation failed, using fallback buffer"));
		}
  }
#endif
}

void FtpServer::begin( const char * _welcomeMessage ) {
	this->anonymousConnection = true;
	this->begin( "anonymous", "anonymous", _welcomeMessage);
}

void FtpServer::end()
{
    // disconnectClient() ends a live transfer and fires FTP_DISCONNECT itself. Without a client a
    // transfer is still open (a dropped WiFi leaves the control socket dead mid-RETR): end it here,
    // so its file closes and the app hears one error or onEnd.
    const bool had_client = client.connected();
    if(had_client) {
        disconnectClient();
    } else {
        abortTransfer();
    }

#if FTP_SERVER_NETWORK_TYPE == NETWORK_ESP32 // && !defined(ARDUINO_ARCH_RP2040)
    ftpServer.end();
    dataServer.end();
#endif

    DEBUG_PRINTLN(F("Stop server!"));

    if (!had_client && FtpServer::_callback) {
  	  FtpServer::_callback(FTP_DISCONNECT, 0, 0);
    }

    cmdStage = FTP_Init;
    transferStage = FTP_Close;
    dataConn = FTP_NoConn;
}
void FtpServer::setLocalIp(IPAddress localIp)
{
	this->localIp = localIp;
}
void FtpServer::credentials( const char * _user, const char * _pass )
{
  if( strlen( _user ) > 0 && strlen( _user ) < FTP_CRED_SIZE )
//    strcpy( user, _user );
	  this->user = _user;
  if( strlen( _pass ) > 0 && strlen( _pass ) < FTP_CRED_SIZE )
//    strcpy( pass, _pass );
	  this->pass = _pass;
}

void FtpServer::iniVariables()
{
  // Default for data port
  dataPort = FTP_DATA_PORT_DFLT;
  
  // Default Data connection is Active
  dataConn = FTP_NoConn;
  
  // Set the root directory
  strcpy( cwdName, "/" );

  rnfrCmd = false;
  transferStage = FTP_Close;

  restartPos = 0;
}

// Runs one round of the transfer in progress. A round that ends it leaves transferStage FTP_Close.
void FtpServer::stepTransfer()
{
	if (transferStage == FTP_Retrieve)   // Retrieve data
			{
		if (!doRetrieve()) {
			transferStage = FTP_Close;
		}
	} else if (transferStage == FTP_Store) // Store data
	{
		if (!doStore()) {
	    	  if (FtpServer::_callback) {
#if (STORAGE_TYPE == STORAGE_SDFAT1 || STORAGE_TYPE == STORAGE_SDFAT2) && (!defined(MAINTAIN_FREE_CLUSTER_COUNT) || !MAINTAIN_FREE_CLUSTER_COUNT)
	    		  FtpServer::_callback(FTP_FREE_SPACE_CHANGE, 0, capacity());
#else
	    		  FtpServer::_callback(FTP_FREE_SPACE_CHANGE, free(), capacity());
#endif
	    	  }

			transferStage = FTP_Close;
		}
	} else if (transferStage == FTP_List || transferStage == FTP_Nlst) // LIST or NLST
			{
		if (!doList()) {
			transferStage = FTP_Close;
		}
	} else if (transferStage == FTP_Mlsd)  // MLSD listing
			{
		if (!doMlsd()) {
			transferStage = FTP_Close;
		}
	} else if (transferStage == FTP_Custom) // caller-driven cooperative transfer
			{
		if (!doCustom()) {
			transferStage = FTP_Close;
		}
	}
}

uint8_t FtpServer::handleFTP() {
#ifdef FTP_ADDITIONAL_DEBUG
//    int8_t data0 = data.status();
	ftpTransfer transferStage0 = transferStage;
	ftpCmd cmdStage0 = cmdStage;
	ftpDataConn dataConn0 = dataConn;
#endif

	if ((int32_t) (millisDelay - millis()) <= 0) {
		if (cmdStage == FTP_Stop) {
			if (client.connected()) {
				DEBUG_PRINTLN(F("Disconnect client!"));
				disconnectClient();
			}
			cmdStage = FTP_Init;
		} else if (cmdStage == FTP_Init)  {  // Ftp server waiting for connection
			abortTransfer();
			iniVariables();
			DEBUG_PRINT(F(" Ftp server waiting for connection on port "));
			DEBUG_PRINTLN(cmdPort);

			cmdStage = FTP_Client;
		} else if (cmdStage == FTP_Client) {    // Ftp server idle
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
			if (client && !client.connected()) {
				client.stop();
				DEBUG_PRINTLN(F("CLIENT STOP!!"));
			}
			client = wifiNinaAccept(ftpServer, 0);
			/*
			 *   CLOSED      = 0,
  LISTEN      = 1,
  SYN_SENT    = 2,
  SYN_RCVD    = 3,
  ESTABLISHED = 4,
  FIN_WAIT_1  = 5,
  FIN_WAIT_2  = 6,
  CLOSE_WAIT  = 7,
  CLOSING     = 8,
  LAST_ACK    = 9,
  TIME_WAIT   = 10
			 *
			 */
//			DEBUG_PRINTLN(status);
#elif (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242))

		  if( ftpServer.hasClient())
		  {
		    client.stop();
		    client = ftpServer.available();
		  }
#else
			if (client && !client.connected()) {
				client.stop();
				DEBUG_PRINTLN(F("CLIENT STOP!!"));
			}
			client = ftpServer.accept();
#endif
			if (client.connected())             // A client connected
			{
				clientConnected();
				millisEndConnection = millis() + 1000L * FTP_AUTH_TIME_OUT; // wait client id for 10 s.
				cmdStage = FTP_User;
			}
		} else {
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiS3 || FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
			static uint32_t lastCtrlPollMs = 0;
			bool pollCtrl = (transferStage == FTP_Close) || ((uint32_t)(millis() - lastCtrlPollMs) >= 250);
			if (pollCtrl) {
				lastCtrlPollMs = millis();
			}
#else
			const bool pollCtrl = true;
#endif
			if (pollCtrl && readChar() > 0)             // got response
			{
				const bool had_transfer = (transferStage != FTP_Close);
				processCommand();
				if (!had_transfer && transferStage != FTP_Close)
					millisLastSend = millis();           // a transfer started: its stall window opens
				if (cmdStage == FTP_Stop)
					millisEndConnection = millis() + 1000L * FTP_AUTH_TIME_OUT; // wait authentication for 10 s.
				else if (cmdStage < FTP_Cmd)
					millisDelay = millis() + 200;     // delay of 100 ms
				else
					millisEndConnection = millis() + 1000L * FTP_TIME_OUT;
			} else if (pollCtrl && !client.connected()) {
				if (FtpServer::_callback) {
				  FtpServer::_callback(FTP_DISCONNECT, 0, 0);
				}

				cmdStage = FTP_Init;
			}
#if FTP_ESP_NETWORK_CLASSES && (FTP_IDLE_PREEMPT_MS > 0)
			// Another client is waiting and this logged-in session is idle: let the new one in
			// (millisEndConnection - FTP_TIME_OUT = time of the last command or data received)
			else if (cmdStage == FTP_Cmd && transferStage == FTP_Close && !client.available()
					&& (int32_t)(millis() - (millisEndConnection - 1000L * FTP_TIME_OUT)) > (int32_t)FTP_IDLE_PREEMPT_MS
					&& ftpServer.hasClient()) {
				DEBUG_PRINTLN(F("New FTP client waiting while current session is idle -> switching client"));
				disconnectClient();
				cmdStage = FTP_Init;
			}
#elif (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiS3 || FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA) && (FTP_IDLE_PREEMPT_MS > 0)
			else if (cmdStage == FTP_Cmd && transferStage == FTP_Close
					&& (int32_t)(millis() - (millisEndConnection - 1000L * FTP_TIME_OUT)) > (int32_t)FTP_IDLE_PREEMPT_MS) {
				static uint32_t lastPreemptCheckMs = 0;
				if ((uint32_t)(millis() - lastPreemptCheckMs) >= 250) {
					lastPreemptCheckMs = millis();
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
					FTP_CLIENT_NETWORK_CLASS newClient = wifiNinaAccept(ftpServer, 0);
#else
					FTP_CLIENT_NETWORK_CLASS newClient = ftpServer.accept();
#endif
					if (newClient && newClient != client && newClient.connected()) {
						DEBUG_PRINTLN(F("New FTP client accepted while current session is idle -> switching client"));
						disconnectClient();
						client = newClient;
						iniVariables();
						clientConnected();
						millisEndConnection = millis() + 1000L * FTP_AUTH_TIME_OUT;
						cmdStage = FTP_User;
					}
				}
			}
#endif
		}
		const bool was_transfer = (transferStage != FTP_Close);
		stepTransfer();

		// A transfer that ends this tick starts the command channel's idle clock, so a transfer
		// that sat in a stall just under the limit, or sent nothing, is not followed by a 530.
		if (was_transfer && transferStage == FTP_Close) {
			millisEndConnection = millis() + 1000L * FTP_TIME_OUT;
		}

		// Out of the chain above, whose tail this was: a running transfer always took its own
		// branch, so the deadline was never reached. doRetrieve() waits a stalled peer out instead
		// of aborting, and RETR, the listings and a custom transfer refresh the deadline only as
		// they send (writeData(), a positive sendChunk()), which makes this the only end for a peer
		// that is gone. They end after FTP_TRANSFER_STALL_TIMEOUT_MS without progress, as STOR does;
		// FTP_TIME_OUT stays the bound of an idle command channel. STOR refreshes the deadline on
		// receipt and is bounded in doStore().
		const bool in_transfer = (transferStage == FTP_Retrieve || transferStage == FTP_List
				|| transferStage == FTP_Nlst || transferStage == FTP_Mlsd || transferStage == FTP_Custom);
		// millisLastSend, not the command-time deadline: a NOOP on the command channel must not
		// restart the window of a transfer whose data connection is shut.
		const bool transfer_stalled = in_transfer
				&& (int32_t) (millis() - millisLastSend) > (int32_t) FTP_TRANSFER_STALL_TIMEOUT_MS;
		if (cmdStage > FTP_Client && (transfer_stalled || (transferStage == FTP_Close
				&& !((int32_t) (millisEndConnection - millis()) > 0)))) {
			DEBUG_PRINTLN(F("Timeout"));
			if (in_transfer) {
				// NOT closeTransfer(): that answers 226. abortTransfer() replies 426 and fires
				// FTP_TRANSFER_ERROR, which releases what the app took.
				abortTransfer();
			} else {
				client.println(F("530 Timeout"));
			}
			millisDelay = millis() + 200;       // delay of 200 ms
			cmdStage = FTP_Stop;
		}

#ifdef FTP_ADDITIONAL_DEBUG
		if (cmdStage != cmdStage0 || transferStage != transferStage0
				|| dataConn != dataConn0) {
			DEBUG_PRINT(F("  Command Old: "));
			DEBUG_PRINT(cmdStage0);
			DEBUG_PRINT(F("  Transfer Old: "));
			DEBUG_PRINT(transferStage0);
			DEBUG_PRINT(F("  Data Old: "));
			DEBUG_PRINTLN(dataConn0);

			DEBUG_PRINT(F("  Command    : "));
			DEBUG_PRINT(cmdStage);
			DEBUG_PRINT(F("  Transfer    : "));
			DEBUG_PRINT(transferStage);
			DEBUG_PRINT(F("  Data    : "));
			DEBUG_PRINTLN(dataConn);
		}
#endif
	}
	return cmdStage | (transferStage << 3) | (dataConn << 6);
}

void FtpServer::endClosedTransfer()
{
  if( transferStage != FTP_Close && ! data.connected()) stepTransfer();
}

void FtpServer::clientConnected()
{
  DEBUG_PRINTLN( F(" Client connected!") );
  client.print  (F("220--- ")); client.print(welcomeMessage); client.println(F(" ---"));
  client.println(F("    --   By Renzo Mischianti   --"));
  client.print  (F("220 --   Version ")); client.print(FTP_SERVER_VERSION); client.println(F("   --"));
  iCL = 0;
  if (FtpServer::_callback) {
	  FtpServer::_callback(FTP_CONNECT, 0, 0);
  }

}

void FtpServer::disconnectClient()
{
	DEBUG_PRINTLN( F(" Disconnecting client") );

  abortTransfer();
  client.println(F("221 Goodbye") );

  // Ensure the client socket is properly closed on all platforms before callback
  if( client ) {
    // Stop/close the TCP client to free the connection
    client.stop();
  }
  if( data ) {
    data.stop();
  }

  if (FtpServer::_callback) {
	  FtpServer::_callback(FTP_DISCONNECT, 0, 0);
  }
}

// --- FtpResponse: the narrow capability facade handed to a command hook (see FtpServer.h).
// Each method acts on the owning server's internals via friendship. ---
void FtpResponse::reply( const char * line )
{
  server_.client.println( line );
  server_._replied = true;                 // marks the command handled (built-in skipped)
}

void FtpResponse::rewriteCommand( const char * cmd, const char * param )
{
  if( cmd != server_.command )              // a hook may pass back server_.command itself; strncpy must not overlap
    strncpy( server_.command, cmd, sizeof( server_.command ) - 1 );
  server_.command[ sizeof( server_.command ) - 1 ] = '\0';
  size_t n = param ? strnlen( param, sizeof( server_.cmdLine ) - 1 ) : 0;
  memmove( server_.cmdLine, param ? param : "", n );   // memmove: param may point into cmdLine
  server_.cmdLine[ n ] = '\0';
  server_.parameter = server_.cmdLine;
}

bool FtpResponse::isAuthenticated() const
{
  return server_.cmdStage == FTP_Cmd;
}

void FtpResponse::setAuthenticated( bool authenticated )
{
  server_.cmdStage = authenticated ? FTP_Cmd : FTP_User;
}

bool FtpResponse::beginCustomTransfer( const CustomTransfer * xfer, void * ctx )
{
  // Handled on every path. _replied is per command (reset before each hook call), so a later
  // command (e.g. ABOR) arriving while the transfer runs is NOT swallowed — it falls through to
  // its built-in. Keying off transferStage instead would block every command for the whole transfer.
  server_._replied = true;

  // One transfer at a time: dataConnect() returns at once on an open data connection, so a
  // second start would overwrite _xfer/_customCtx and the running one would never reach onEnd.
  // The refusal is the command's reply; the running transfer is left untouched.
  if( server_.transferStage != FTP_Close )
  {
    server_.client.println( F("425 Transfer in progress") );
    return false;
  }
  if( ! server_.dataConnect( true ) )     // open data connection + send "150"; false on failure
    return false;                         // dataConnect() answered; the built-in must not answer too
  server_._xfer = xfer;
  server_._customCtx = ctx;
  server_.transferStage = FTP_Custom;
  server_.bytesTransfered = 0;              // progress accumulator, same one the built-in uses
  server_.restartPos = 0;                   // a REST offset is for the next built-in RETR only
  if( server_._transferCallback )           // mirror RETR: announce the transfer start (size unknown → 0)
    server_._transferCallback( FTP_DOWNLOAD_START, xfer->name, 0 );
  return true;
}

// Push one chunk of the active custom transfer; false ends it (finishCustom already ran).
bool FtpServer::doCustom()
{
  // A sendChunk() that only writes cannot see a dropped data connection; RETR aborts on it.
  if( ! data.connected())
  {
    finishCustom( CustomTransfer::TR_ABORTED );
    return false;
  }
  int r = _xfer->sendChunk( _customCtx, data );
  if( r > 0 )                             // bytes written this tick — report progress, continue
  {
    bytesTransfered += r;
    noteSent();
    if( FtpServer::_transferCallback )
      FtpServer::_transferCallback( FTP_DOWNLOAD, _xfer->name, bytesTransfered );
    return true;
  }
  if( r == 0 )                            // yielded (nothing to send this tick); no progress
    return true;
  finishCustom( r == -1 ? CustomTransfer::TR_DONE : CustomTransfer::TR_ABORTED );
  return false;
}

// End a custom transfer exactly once: onEnd() (caller cleanup + optional custom final line),
// then the final response (custom or default), close the data connection, clear state.
void FtpServer::finishCustom( CustomTransfer::TransferResult result )
{
  const char * line = _xfer->onEnd ? _xfer->onEnd( _customCtx, result ) : nullptr;

  closeData();

  client.println( line && *line ? line
                                : ( result == CustomTransfer::TR_DONE ? "226 Transfer complete" : "426 Transfer aborted" ) );
  if( FtpServer::_transferCallback )       // mirror RETR: report the terminal outcome + total bytes
    FtpServer::_transferCallback( result == CustomTransfer::TR_DONE ? FTP_TRANSFER_STOP : FTP_TRANSFER_ERROR,
                                  _xfer->name, bytesTransfered );
  _xfer = nullptr;
  _customCtx = nullptr;
  transferStage = FTP_Close;
}

bool FtpServer::processCommand()
{
  ///////////////////////////////////////
  //                                   //
  //      AUTHENTICATION COMMANDS      //
  //                                   //
  ///////////////////////////////////////

  // RoSchmi added the next two lines
  DEBUG_PRINT(F("Command is: "));
  DEBUG_PRINTLN(command);

  // A client that closed the data connection and sent its next command at once has that command
  // read before the transfer notices the close. The transfer ends first, so its 226 or 426 precedes
  // this command's reply and the command is not refused as a transfer in progress.
  endClosedTransfer();

  // Command hook: runs before the built-in dispatch. reply() marks the command as handled (the
  // built-in is skipped); rewriteCommand() changes which command runs; doing nothing lets the
  // original run.
  _replied = false;
  if( _commandHandler )
  {
    FtpResponse res( *this );
    _commandHandler( res, command, parameter );
  }

  if( _replied )
    return true;

  //
  //  USER - User Identity 
  //
  if( CommandIs( "USER" ))
  {
	  DEBUG_PRINT(F("USER: "));
	  DEBUG_PRINT(parameter);
	  DEBUG_PRINT(F(" "));
	  DEBUG_PRINTLN(user);

	if (this->anonymousConnection &&  ! strcmp( parameter, user )) {
    	DEBUG_PRINTLN( F(" Anonymous authentication Ok. Waiting for commands.") );

      client.println(F("230 Ok") );
      cmdStage = FTP_Cmd;
	} else if( ! strcmp( parameter, user ))
    {
      client.println(F("331 Ok. Password required") );
      strcpy( cwdName, "/" );
      cmdStage = FTP_Pass;
    }
    else
    {
      DEBUG_PRINTLN(F("530 ") );
      client.println(F("530 ") );
      cmdStage = FTP_Stop;
    }
  }
  //
  //  PASS - Password
  //
  else if( CommandIs( "PASS" ))
  {
	  DEBUG_PRINT(F("PASS: "));
	  DEBUG_PRINTLN(pass);
	  DEBUG_PRINT(F("PASS PARAM: "));
	  DEBUG_PRINTLN(parameter);
	  DEBUG_PRINT(F("PASS OK: "));
	  DEBUG_PRINTLN(strcmp( parameter, pass ));
    if( cmdStage != FTP_Pass )
    {
      client.println(F("503 ") );
      cmdStage = FTP_Stop;
    }
    if( ! strcmp( parameter, pass ))
    {
    	DEBUG_PRINTLN( F(" Authentication Ok. Waiting for commands.") );

      client.println(F("230 Ok") );
      cmdStage = FTP_Cmd;
    }
    else
    {
    	client.println( F("530 Wrong password!") );
      cmdStage = FTP_Stop;
    }
  }
  //
  //  FEAT - New Features
  //
  else if( CommandIs( "FEAT" ))
  {
    client.println(F("211-Extensions supported:"));
    client.println(F(" MLST type*;modify*;size*;") );
    client.println(F(" MLSD") );
    client.println(F(" MDTM") );
    client.println(F(" MFMT") );
#ifdef UTF8_SUPPORT
	client.println(F(" UTF8") );
#endif
    client.println(F(" EPSV") );
    client.println(F(" SIZE") );
    client.println(F(" SITE FREE") );
    client.println(F("211 End.") );
  }
  //
  //  AUTH - Not implemented
  //
  else if( CommandIs( "AUTH" )) {
    client.println(F("502 ") );
  }
  //
  //  SYST - System
  //
  else if( CommandIs( "SYST" ))
  {
    DEBUG_PRINTLN(F("215 ESP"));
    client.println(F("215 ESP"));
//    FtpOutCli << F("215 ESP") << endl;
  }
  //
#ifdef UTF8_SUPPORT
  //  OPTS
  //
  else if( CommandIs( "OPTS" )) {
    if( ParameterIs( "UTF8 ON" ) || ParameterIs( "utf8 on" )) {
      client.println(F("200 OK, UTF8 ON") );
      DEBUG_PRINTLN(F("200 OK, UTF8 ON") );
    } else {
      client.println(F("504 Unknown OPTS") );
      DEBUG_PRINTLN(F("504 Unknown OPTS") );
    }
  }
  //
#endif

  //
  //  Unrecognized commands at stage of authentication
  //
  else if( cmdStage < FTP_Cmd )
  {
    client.println(F("530 ") );
    cmdStage = FTP_Stop;
  }

  ///////////////////////////////////////
  //                                   //
  //      ACCESS CONTROL COMMANDS      //
  //                                   //
  ///////////////////////////////////////

  //
  //  PWD - Print Directory
  //
  else if( CommandIs( "PWD" ) ||
           ( CommandIs( "CWD" ) && ParameterIs( "." ))) {
	  client.print( F("257 \"")); client.print( cwdName ); client.print( F("\"") ); client.println( F(" is your current directory") );
  //
  //  CDUP - Change to Parent Directory 
  //
  } else if( CommandIs( "CDUP" ) ||
           ( CommandIs( "CWD" ) && ParameterIs( ".." )))
  {
    bool ok = false;
    
    if( strlen( cwdName ) > 1 )            // do nothing if cwdName is root
    {
      // if cwdName ends with '/', remove it (must not append)
      if( cwdName[ strlen( cwdName ) - 1 ] == '/' ) {
        cwdName[ strlen( cwdName ) - 1 ] = 0;
      }
      // search last '/'
      char * pSep = strrchr( cwdName, '/' );
      ok = pSep > cwdName;
      // if found, ends the string on its position
      if( ok )
      {
        * pSep = 0;
        ok = exists( cwdName );
      }
    }
    // if an error appends, move to root
    if( ! ok ) {
      strcpy( cwdName, "/" );
    }
    client.print( F("250 Ok. Current directory is ") ); client.println( cwdName );
  }
  //
  //  CWD - Change Working Directory
  //
  else if( CommandIs( "CWD" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makeExistsPath( path ))
    {
      strcpy( cwdName, path );
      client.print( F("250 Directory changed to ") ); client.print(cwdName); client.println();
    }
  }
  //
  //  QUIT
  //
  else if( CommandIs( "QUIT" ))
  {
    disconnectClient();
    cmdStage = FTP_Init;
  }

  ///////////////////////////////////////
  //                                   //
  //    TRANSFER PARAMETER COMMANDS    //
  //                                   //
  ///////////////////////////////////////

  //
  //  MODE - Transfer Mode 
  //
  else if( CommandIs( "MODE" ))
  {
    if( ParameterIs( "S" )) {
      client.println(F("200 S Ok") );
    } else {
      client.println(F("504 Only S(tream) is supported") );
    }
  }
  //
  //  A data command while a transfer runs: dataConnect() returns at once on the open
  //  connection, so a second transfer would overwrite the running one's state (file, dir),
  //  and PASV, EPSV and PORT stop its data socket. This guard precedes all of them.
  else if( transferStage != FTP_Close && ( CommandIs( "PASV" ) || CommandIs( "EPSV" ) || CommandIs( "PORT" )
           || CommandIs( "LIST" ) || CommandIs( "NLST" ) || CommandIs( "MLSD" )
           || CommandIs( "RETR" ) || CommandIs( "STOR" ) || CommandIs( "APPE" )))
  {
    client.println( F("425 Transfer in progress") );
  }
  //
  //  PASV - Passive Connection management
  //
  else if( CommandIs( "PASV" ))
  {
    data.stop();
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
    if (dataServer.status() == CLOSED) {
      dataServer.begin();
    }
#else
    dataServer.begin();
#endif
    if (((((uint32_t) NET_CLASS.localIP()) & ((uint32_t) NET_CLASS.subnetMask())) ==
       (((uint32_t) client.remoteIP()) & ((uint32_t) NET_CLASS.subnetMask()))) && (uint32_t)localIp <= 0) {
      dataIp = NET_CLASS.localIP();
    } else {
      dataIp = localIp;
    }
    DEBUG_PRINT( F(" IP: ") );
    DEBUG_PRINT( int( dataIp[0]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[1]) ); DEBUG_PRINT( F(".") );
    DEBUG_PRINT( int( dataIp[2]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINTLN( int( dataIp[3]) );

#if ((FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_ESP8266_ASYNC) || (FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_ESP8266) || (FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_ESP8266) || (FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_ESP32)) // || 	(FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_WiFiNINA)  || (FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_SEEED_RTL8720DN))
    if (dataIp.toString() ==  F("0.0.0.0")) {
    	dataIp = NET_CLASS.softAPIP();
    }
#endif
    DEBUG_PRINT( F(" Soft IP: ") );
	DEBUG_PRINT( int( dataIp[0]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[1]) ); DEBUG_PRINT( F(".") );
	DEBUG_PRINT( int( dataIp[2]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINTLN( int( dataIp[3]) );

    dataPort = pasvPort;
    DEBUG_PRINTLN( F(" Connection management set to passive") );
    DEBUG_PRINT( F(" Listening at ") );
    DEBUG_PRINT( int( dataIp[0]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[1]) ); DEBUG_PRINT( F(".") );
    DEBUG_PRINT( int( dataIp[2]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[3]) );
    DEBUG_PRINT( F(":") ); DEBUG_PRINTLN( dataPort );

//    client.print( F("227 Entering Passive Mode") ); client.print( F(" (") );
//    client.print( int( dataIp[0]) ); client.print( F(",") ); client.print( int( dataIp[1]) ); client.print( F(",") );
//    client.print( int( dataIp[2]) ); client.print( F(",") ); client.print( int( dataIp[3]) ); client.print( F(",") );
//    client.print( ( dataPort >> 8 ) ); client.print( F(",") ); client.print( ( dataPort & 255 ) ); client.println( F(")") );

      char buffer[64]; // Ensure the buffer is large enough to hold the message
      snprintf(buffer, sizeof(buffer),
               "227 Entering Passive Mode (%d,%d,%d,%d,%d,%d)",
               int(dataIp[0]), int(dataIp[1]), int(dataIp[2]), int(dataIp[3]),
               dataPort >> 8, dataPort & 255);

      client.println(buffer);

    dataConn = FTP_Pasive;
  }
  //
  //  EPSV - Extended Passive Connection management (RFC 2428)
  //
  else if( CommandIs( "EPSV" ))
  {
    if( parameter != nullptr && strlen( parameter ) > 0 && ! ParameterIs( "1" ) && ! ParameterIs( "ALL" )) {
      client.println(F("522 Network protocol not supported, use (1)"));
    } else {
      data.stop();
#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
      if (dataServer.status() == CLOSED) {
        dataServer.begin();
      }
#else
      dataServer.begin();
#endif
      dataPort = pasvPort;
      DEBUG_PRINTLN( F(" Connection management set to extended passive") );
      DEBUG_PRINT( F(" Listening at port ") ); DEBUG_PRINTLN( dataPort );

      // Format the 229 line first and send it whole, as PASV does for 227.
      // Sent as three print() calls, the first segment ended at "(|||" and
      // never reached a client routed through a MikroTik AP (tcpdump on the
      // client: no 229 segment in 5 s, 3 retransmits in 15 s), so it never
      // learned the data port. The device that dropped it was not isolated.
      char buffer[64];
      snprintf(buffer, sizeof(buffer), "229 Entering Extended Passive Mode (|||%d|)", dataPort);
      client.println(buffer);

      dataConn = FTP_Pasive;
    }
  }
  //
  //  PORT - Data Port
  //
  else if( CommandIs( "PORT" ))
  {
    data.stop();
    // get IP of data client
    dataIp[ 0 ] = atoi( parameter );
    char * p = strchr( parameter, ',' );
    for( uint8_t i = 1; i < 4; i ++ )
    {
      dataIp[ i ] = atoi( ++ p );
      p = strchr( p, ',' );
    }
    // get port of data client
    dataPort = 256 * atoi( ++ p );
    p = strchr( p, ',' );
    dataPort += atoi( ++ p );
    if( p == nullptr ) {
      client.println(F("501 Can't interpret parameters") );
    } else
    {
    	DEBUG_PRINT( F(" Data IP set to ") ); DEBUG_PRINT( int( dataIp[0]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[1]) );
    	DEBUG_PRINT( F(".") ); DEBUG_PRINT( int( dataIp[2]) ); DEBUG_PRINT( F(".") ); DEBUG_PRINTLN( int( dataIp[3]) );
    	DEBUG_PRINT( F(" Data port set to ") ); DEBUG_PRINTLN( dataPort );

      client.println(F("200 PORT command successful") );
      dataConn = FTP_Active;
    }
  }
  //
  //  STRU - File Structure
  //
  else if( CommandIs( "STRU" ))
  {
    if( ParameterIs( "F" )) {
      client.println(F("200 F Ok") );
    // else if( ParameterIs( "R" ))
    //  client.println(F("200 B Ok") );
    }else{
      client.println(F("504 Only F(ile) is supported") );
    }
  }
  //
  //  TYPE - Data Type
  //
  else if( CommandIs( "TYPE" ))
  {
    if( ParameterIs( "A" )) {
      client.println(F("200 TYPE is now ASCII"));
    } else if( ParameterIs( "I" )) {
      client.println(F("200 TYPE is now 8-bit binary") );
    } else {
      client.println(F("504 Unknown TYPE") );
    }
  }

  ///////////////////////////////////////
  //                                   //
  //        FTP SERVICE COMMANDS       //
  //                                   //
  ///////////////////////////////////////

  //
  //  ABOR - Abort
  //
  else if( CommandIs( "ABOR" ))
  {
    abortTransfer();
    client.println(F("226 Data connection closed"));
  }
  //
  //  DELE - Delete a File 
  //
  else if( CommandIs( "DELE" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makeExistsPath( path )) {
      if( remove( path )) {
        client.print( F("250 Deleted ") ); client.println( parameter );
    	  if (FtpServer::_callback) {
#if (STORAGE_TYPE == STORAGE_SDFAT1 || STORAGE_TYPE == STORAGE_SDFAT2) && (!defined(MAINTAIN_FREE_CLUSTER_COUNT) || !MAINTAIN_FREE_CLUSTER_COUNT)
    		  FtpServer::_callback(FTP_FREE_SPACE_CHANGE, 0, capacity());
#else
    		  FtpServer::_callback(FTP_FREE_SPACE_CHANGE, free(), capacity());
#endif
    	  }
      } else {
    	  client.print( F("450 Can't delete ") ); client.println( parameter );
      }
    }
  }
  //
  //  LIST - List
  //  NLST - Name List
  //  MLSD - Listing for Machine Processing (see RFC 3659)
  //
  else if( CommandIs( "LIST" ) || CommandIs( "NLST" ) || CommandIs( "MLSD" ))
  {
	DEBUG_PRINTLN(F("List of file!!"));

    if( dataConnect()){
      if( openDir( & dir ))
      {
    	DEBUG_PRINTLN(F("Dir opened!!"));

        nbMatch = 0;
        // Reset here rather than where a listing ends: a client that drops the data
        // connection mid-entry ends one through neither closeTransfer() nor abortTransfer(),
        // and the entry left pending would open the next listing.
        listLineLen = listLineSent = 0;
        if( CommandIs( "LIST" ))
          transferStage = FTP_List;
        else if( CommandIs( "NLST" ))
          transferStage = FTP_Nlst;
        else
          transferStage = FTP_Mlsd;
      }
      else {
    	  DEBUG_PRINTLN(F("List Data stop!!"));
    	  data.stop();
      }
    }
  }
  //
  //  MLST - Listing for Machine Processing (see RFC 3659)
  //
  else if( CommandIs( "MLST" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    uint16_t dat=0, tim=0;
    char dtStr[ 15 ];
    bool isdir;
    if( haveParameter() && makeExistsPath( path )){
      // RFC 3659 makes every fact optional: a file without a time lists without Modify.
      const bool timed = getFileModTime( path, &dat, &tim );
      {
        isdir = isDir( path );
        client.println( F("250-Begin") );
        client.print( F(" Type=") ); client.print( ( isdir ? F("dir") : F("file")) );
        if( timed ) { client.print( F(";Modify=") ); client.print( makeDateTimeStr( dtStr, dat, tim ) ); }
        if( ! isdir )
        {
          if( openFile( path, FTP_FILE_READ ))
          {
            client.print( F(";Size=") ); client.print( (unsigned long) fileSize( file ) );
            file.close();
          }
        }
        client.print( F("; ") ); client.println( path );
        client.println( F("250 End.") );
      }
    }
  }
  //
  //  NOOP
  //
  else if( CommandIs( "NOOP" )) {
    client.println(F("200 Zzz...") );
  }
  //  HELP
  //
  else if( CommandIs( "HELP" )) {
    client.println(F("200 Commands implemented:") );
	client.println(F("      USER, PASS, AUTH (AUTH only return 'not implemented' code)") );
	client.println(F("      CDUP, CWD, PWD, QUIT, NOOP") );
	client.println(F("      MODE, PASV, PORT, STRU, TYPE") );
	client.println(F("      ABOR, DELE, LIST, NLST, MLST, MLSD") );
	client.println(F("      APPE, RETR, STOR") );
	client.println(F("      MKD,  RMD") );
	client.println(F("      RNTO, RNFR") );
	client.println(F("      MDTM, MFMT") );
	client.println(F("      FEAT, SIZE") );
	client.println(F("      SITE FREE") );
	client.println(F("      HELP") );
  }
  //
  //  RETR - Retrieve
  //
  else if( CommandIs( "RETR" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makeExistsPath( path )) {
      if( ! openFile( path, FTP_FILE_READ )) {
        restartPos = 0;                 // the REST offset was for this RETR, which failed
        client.print( F("450 Can't open ") ); client.print( parameter );
      } else if( dataConnect( false ))
      {
        file.seek(0);
    	  DEBUG_PRINT( F(" Sending ") ); DEBUG_PRINT( parameter ); DEBUG_PRINT( F(" size ") ); DEBUG_PRINTLN( (unsigned long) fileSize( file )  );

		  if (FtpServer::_transferCallback) {
			  FtpServer::_transferCallback(FTP_DOWNLOAD_START, parameter,  (unsigned long) fileSize( file ));
		  }


        client.print( F("150-Connected to port ") ); client.println( dataPort );
        client.print( F("150 ") ); client.print( (unsigned long) fileSize( file ) ); client.println( F(" bytes to download") );
        millisBeginTrans = millis();
        bytesTransfered = 0;
        retrTailLen = 0;
        transferStage = FTP_Retrieve;
      }
    }
  }
  // REST - Restart file transfer at a specific byte offset
  else if (CommandIs("REST")) {
      if (haveParameter()) {
          // fseek's long and the VFS lseek's off_t are signed 32 bits: a seek to 2 GiB or more fails.
          unsigned long offset = strtoul(parameter, nullptr, 10);
          if (offset > 0x7FFFFFFFUL) {
              restartPos = 0; // a refused REST replaces the earlier one: the next RETR starts at 0
              client.println(F("501 REST offset must be below 2147483648 (2 GiB)."));
          } else {
              restartPos = offset;
              client.print(F("350 Restarting at "));
              client.print(restartPos);
              client.println(F(". Ready to resume transfer."));
          }
      } else {
          client.println(F("501 Syntax error in parameters or arguments."));
      }
  }
  //
  //  STOR - Store
  //  APPE - Append
  //
  else if( CommandIs( "STOR" ) || CommandIs( "APPE" ))
  {
    restartPos = 0;                     // a REST offset is for the next RETR only
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makePath( path ))
    {
#if (STORAGE_TYPE == STORAGE_SD)
#if defined(__AVR__)
      // On AVR with the standard SD library, filenames may need to be 8.3.
      if (!is8dot3(path)) {
  #ifdef FTP_SD_TRUNCATE_8_3
        // Truncate and normalize to 8.3
        char newPath[FTP_CWD_SIZE];
        truncateTo8dot3(newPath, path);
        DEBUG_PRINT(F("Filename not 8.3, truncated to: "));
        DEBUG_PRINTLN(newPath);
        // copy truncated path back into path
        strncpy(path, newPath, FTP_CWD_SIZE - 1);
        path[FTP_CWD_SIZE - 1] = '\0';
        // also update parameter (basename) for logging/callbacks
        char* pparam = strrchr(parameter, '/');
        char* pname = strrchr(path, '/');
        if (pparam) {
            pparam++; // point to basename within original parameter buffer
            if (pname)
                strncpy(pparam, pname + 1, FTP_FIL_SIZE - 1);
            else
                strncpy(pparam, path, FTP_FIL_SIZE - 1);
            pparam[FTP_FIL_SIZE - 1] = '\0';
        }
  #else
        client.println(F("553 File name not allowed: not 8.3 format"));
        return true;
  #endif
      }
#endif
#endif

      // Ensure any previous data connection is closed before starting
      data.stop();

      // Open the data connection before touching the file: when it fails (425)
      // an existing file must be left intact, not removed or truncated
      if( ! dataConnect( false )) {
        // dataConnect already sends a 425 No data connection when it fails
        DEBUG_PRINTLN(F("Data connection failed for STOR/APPE"));
        transferStage = FTP_Close;
      } else {
        bool open;

        // If STOR and file exists we remove it first to ensure overwrite
        if (CommandIs("STOR") && exists(path)) {
          DEBUG_PRINTLN(F("STOR - existing file will be removed for overwrite"));
          // try to remove; ignore result, openFile with create should still work
          remove(path);
        }

        if( exists( path )) {
          DEBUG_PRINTLN(F("APPEND FILE!!"));
          open = openFile( path, ( CommandIs( "APPE" ) ? FTP_FILE_WRITE_APPEND : FTP_FILE_WRITE_CREATE ));
        } else {
          DEBUG_PRINTLN(F("CREATE FILE!!"));
          open = openFile( path, FTP_FILE_WRITE_CREATE );
        }

        DEBUG_PRINT(F("open/create "));
        DEBUG_PRINTLN(open);
        if( ! open ){
          client.print( F("451 Can't open/create ") ); client.println( parameter );
          // ensure no dangling file or data connection
          file.close();
          data.stop();
          transferStage = FTP_Close;
        } else {
          client.print( F("150 Accepted data connection to port ") ); client.println( dataPort );
          DEBUG_PRINT( F(" Receiving ") ); DEBUG_PRINTLN( parameter );

          millisBeginTrans = millis();
          bytesTransfered = 0;
          transferStage = FTP_Store;

          if (FtpServer::_transferCallback) {
            FtpServer::_transferCallback(FTP_UPLOAD_START, parameter, bytesTransfered);
          }
        }
      }
    }
  }
  ///////////////////////////////////////
  //                                   //
  //         REST COMMAND              //
  //                                   //
  ///////////////////////////////////////

  // REST - Restart file transfer at a specific byte offset
  else if (CommandIs("REST")) {
      if (haveParameter()) {
          // fseek's long and the VFS lseek's off_t are signed 32 bits: a seek to 2 GiB or more fails.
          unsigned long offset = strtoul(parameter, nullptr, 10);
          if (offset > 0x7FFFFFFFUL) {
              restartPos = 0; // a refused REST replaces the earlier one: the next RETR starts at 0
              client.println(F("501 REST offset must be below 2147483648 (2 GiB)."));
          } else {
              restartPos = offset;
              client.print(F("350 Restarting at "));
              client.print(restartPos);
              client.println(F(". Ready to resume transfer."));
          }
      } else {
          client.println(F("501 Syntax error in parameters or arguments."));
      }
  }
  // STAT
  // Display status information about a specific file or the FTP server.
  else if (CommandIs("STAT")) {
      if (haveParameter()) {
          char path[FTP_CWD_SIZE]{ 0 };
          if (makeExistsPath(path)) {
              client.println(F("211-File status:"));
              client.print(F(" Size: "));
              client.println(fileSize(file));
              client.println(F("211 End of status."));
          } else {
              client.println(F("450 File not found."));
          }
      } else {
          client.println(F("211-Server status:"));
          client.print(F(" Current directory: "));
          client.println(cwdName);
          client.println(F("211 End of status."));
      }
  }
  // ALLO
  else if (CommandIs("ALLO")) {
      if (haveParameter()) {
          client.println(F("202 ALLO command ignored; allocation is not necessary."));
      } else {
          client.println(F("501 Syntax error in parameters or arguments."));
      }
  }

  //
  //  MKD - Make Directory
  //
  else if( CommandIs( "MKD" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makePath( path ))
    {
      if( exists( path )) {
    	  client.print( F("521 \"") ); client.print( parameter ); client.println( F("\" directory already exists") );
      } else
      {
    	  DEBUG_PRINT( F(" Creating directory ")); DEBUG_PRINTLN( parameter );

#if STORAGE_TYPE != STORAGE_SPIFFS
        if( makeDir( path )) {
        	client.print( F("257 \"") ); client.print( parameter ); client.print( F("\"") ); client.println( F(" created") );
        } else {
#endif
        	client.print( F("550 Can't create \"") ); client.print( parameter ); client.println( F("\"") );
#if STORAGE_TYPE != STORAGE_SPIFFS
        }
#endif
      }
    }
  }
  //
  //  RMD - Remove a Directory 
  //
  else if( CommandIs( "RMD" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makeExistsPath( path )) {
      if( removeDir( path ))
      {
    	  DEBUG_PRINT( F(" Deleting ") ); DEBUG_PRINTLN( path );

    	  client.print( F("250 \"") ); client.print( parameter ); client.println( F("\" deleted") );
      }
      else {
    	  client.print( F("550 Can't remove \"") ); client.print( parameter ); client.println( F("\". Directory not empty?") );
      }
    }
  }
  //
  //  RNFR - Rename From 
  //
  else if( CommandIs( "RNFR" ))
  {
    rnfrName[ 0 ] = 0;
    if( haveParameter() && makeExistsPath( rnfrName ))
    {
    	DEBUG_PRINT( F(" Ready for renaming ") ); DEBUG_PRINTLN( rnfrName );

      client.println(F("350 RNFR accepted - file exists, ready for destination") );
      rnfrCmd = true;
    }
  }
  //
  //  RNTO - Rename To 
  //
  else if( CommandIs( "RNTO" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    char dirp[ FTP_FIL_SIZE ];
    if( strlen( rnfrName ) == 0 || ! rnfrCmd ) {
      client.println(F("503 Need RNFR before RNTO") );
    } else if( haveParameter() && makePath( path ))
    {
      if( exists( path )) {
        client.print( F("553 ") ); client.print( parameter ); client.println( F(" already exists") );
      } else
      {
        strcpy( dirp, path );
        char * psep = strrchr( dirp, '/' );
        bool fail = psep == nullptr;
        if( ! fail )
        {
          if( psep == dirp )
            psep ++;
          * psep = 0;
//          fail = ! isDir( dirp );
//          if( fail ) {
//        	  client.print( F("550 \"") ); client.print( dirp ); client.println( F("\" is not directory") );
//          } else
//          {
        	  DEBUG_PRINT( F(" Renaming ") ); DEBUG_PRINT( rnfrName ); DEBUG_PRINT( F(" to ") ); DEBUG_PRINTLN( path );

            if( rename( rnfrName, path ))
              client.println(F("250 File successfully renamed or moved") );
            else
              fail = true;
//          }
        }
        if( fail )
          client.println(F("451 Rename/move failure") );
      }
    }
    rnfrCmd = false;
  }
  /*
  //
  //  SYST - System
  //
  else if( CommandIs( "SYST" ))
    FtpOutCli << F("215 MSDOS") << endl;
  */
  
  ///////////////////////////////////////
  //                                   //
  //   EXTENSIONS COMMANDS (RFC 3659)  //
  //                                   //
  ///////////////////////////////////////

  //
  //  MDTM && MFMT - File Modification Time (see RFC 3659)
  //
  else if( CommandIs( "MDTM" ) || CommandIs( "MFMT" ))
  {
    if( haveParameter())
    {
      char path[ FTP_CWD_SIZE ]{ 0 };
      char * fname = parameter;
      uint16_t year;
      uint8_t month, day, hour, minute, second, setTime;
      char dt[ 15 ];
      bool mdtm = CommandIs( "MDTM" );

      setTime = getDateTime( dt, & year, & month, & day, & hour, & minute, & second );
      // fname point to file name
      fname += setTime;
      if( strlen( fname ) <= 0 ) {
        client.println(F("501 No file name") );
      } else if( makeExistsPath( path, fname )) {
        if( setTime ) // set file modification time
        {
          if( timeStamp( path, year, month, day, hour, minute, second )) {
            client.print( F("213 ") ); client.println( dt );
          } else {
            client.println(F("550 Unable to modify time" ));
          }
        }
        else if( mdtm ) // get file modification time
        {
          uint16_t dat=0, tim=0;
          char dtStr[ 15 ];
          if( getFileModTime( path, &dat, &tim )) {
            client.print( F("213 ") ); client.println( makeDateTimeStr( dtStr, dat, tim ) );
          } else {
            client.println(F("550 Unable to retrieve time") );
          }
        }
      }
    }
  }
  //
  //  SIZE - Size of the file
  //
  else if( CommandIs( "SIZE" ))
  {
    char path[ FTP_CWD_SIZE ]{ 0 };
    if( haveParameter() && makeExistsPath( path )) {
      if( ! openFile( path, FTP_FILE_READ )) {
        client.print( F("450 Can't open ") ); client.println( parameter );
      } else
      {
        client.print( F("213 ") ); client.println( (unsigned long) fileSize( file ) );
        file.close();
      }
    }
  }
  //
  //  SITE - System command
  //
  else if( CommandIs( "SITE" ))
  {
    if( ParameterIs( "FREE" ))
    {
      // Always kB. No figure when there is none to give.
#if defined(FTP_SPACE_UNKNOWN)
      // The backend has no size: permanent, so 504, not implemented for that parameter.
      client.println( F("504 Free space unknown on this storage.") );
#else
      uint32_t freeKB, capa;
      if( !spaceKB( freeKB, capa )) {
        // The size read failed (a card gone or not mounted): may pass, so 451, local error.
        client.println( F("451 Free space unknown: the size read failed.") );
      } else {
        client.print( F("200 ") ); client.print( freeKB ); client.print( F(" kB free of ") );
        client.print( capa ); client.println( F(" kB capacity") );
      }
#endif
    }
    else {
    	client.print( F("500 Unknown SITE command ") ); client.println( parameter );
    }
  }
  //
  //  Unrecognized commands ...
  //
  else
    client.println(F("500 Unknown command") );
  return true;
}

int FtpServer::dataConnect( bool out150 )
{
  if( ! data.connected()) {
    if( dataConn == FTP_Pasive )
    {
      // wait for the passive data connection (FTP_DATA_CONNECT_TIMEOUT_MS, then a shorter retry):
      // handleFTP() is blocked meanwhile, so the total must stay below the client timeout
      uint32_t start = millis();
      const uint32_t timeout_ms = FTP_DATA_CONNECT_TIMEOUT_MS;
      const uint32_t retry_timeout_ms = FTP_DATA_CONNECT_TIMEOUT_MS / 2;
      while( ! data.connected() && client.connected() && (uint32_t)(millis() - start) < timeout_ms )
      {
        #if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
              data = wifiNinaAccept(dataServer, 0);
        #elif (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242)) // || defined(ARDUINO_ARCH_RP2040)
            if( dataServer.hasClient())
            {
              data.stop();
              data = dataServer.available();
            }
        #else
            data = dataServer.accept();
        #endif
        delay( 1 );
      }

      if (!data.connected() && client.connected()) {
        DEBUG_PRINTLN(F("Passive accept timed out, retrying listener once"));
        // Try to restart listener and give it another chance (single retry)
        #if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
        if (dataServer.status() == CLOSED) {
          dataServer.begin();
        }
        #else
        dataServer.begin();
        #endif
        uint32_t start2 = millis();
        while( ! data.connected() && client.connected() && (uint32_t)(millis() - start2) < retry_timeout_ms )
        {
          #if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
                data = wifiNinaAccept(dataServer, 0);
          #elif (defined(ESP8266) && (FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_ASYNC || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266 || FTP_SERVER_NETWORK_TYPE == NETWORK_ESP8266_242))
                if( dataServer.hasClient())
                {
                  data.stop();
                  data = dataServer.available();
                }
          #else
                data = dataServer.accept();
          #endif
          delay( 1 );
        }
        if (data.connected()) {
          DEBUG_PRINTLN(F("Passive accept succeeded on retry"));
        } else {
          DEBUG_PRINTLN(F("Passive accept failed after retry"));
        }
      }
    }
    else if( dataConn == FTP_Active )
    {
      data.connect( dataIp, dataPort );
#if !FTP_ESP_NETWORK_CLASSES
      // give a small window for active connect to succeed
      // (on the ESP cores connect() already blocks with its own timeout)
      uint32_t start = millis();
      while( ! data.connected() && (uint32_t)(millis() - start) < FTP_DATA_CONNECT_TIMEOUT_MS ) {
        delay(1);
      }
#endif
    }
  }

  // If connected, attempt to set NoDelay where supported to avoid Nagle delays
  #if (defined(ESP8266) || defined(ESP32) || FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
    // some client classes expose setNoDelay
    #if FTP_ESP_NETWORK_CLASSES   // WiFiClient of the ESP cores only (EthernetClient has no setNoDelay)
      if (data.connected()) data.setNoDelay(true);
    #endif
  #endif

  if( ! ( data.connected() || data.available())) {
    client.println(F("425 No data connection"));
  } else if( out150 ) {
    client.print( F("150 Accepted data connection to port ") ); client.println( dataPort );
  }

  return  data.connected() || data.available();
}

bool FtpServer::dataConnected()
{
  if( data.connected())
    return true;
  if( FtpServer::_transferCallback && ( transferStage == FTP_Retrieve || transferStage == FTP_Store ))
    FtpServer::_transferCallback( FTP_TRANSFER_ERROR, getFileName( &file ).c_str(), bytesTransfered );
  data.stop();
  client.println(F("426 Data connection closed. Transfer aborted") );
  transferStage = FTP_Close;
  return false;
}
 
bool FtpServer::openDir( FTP_DIR * pdir )
{
	  DEBUG_PRINT(F("OpenDIR cwdName -> "));
	  DEBUG_PRINTLN(cwdName );

  bool openD;
#if (STORAGE_TYPE == STORAGE_LITTLEFS && (defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)))
 if( strlen( cwdName ) == 0 ){
    dir = STORAGE_MANAGER.openDir( "/" );
  } else {
    dir = STORAGE_MANAGER.openDir( cwdName );
  }
  openD = dir.rewind();

  if( ! openD ) {
    client.print( F("550 Can't open directory ") ); client.println( cwdName );
  }
#elif STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC
 if( strlen( cwdName ) == 0 ){
	    dir = STORAGE_MANAGER.open( "/" );
	  } else {
	    dir = STORAGE_MANAGER.open( cwdName );
	  }
	  openD = true;
	  if( ! openD ) {
		client.print( F("550 Can't open directory ") ); client.println( cwdName );
	  }
#elif STORAGE_TYPE == STORAGE_FFAT || (STORAGE_TYPE == STORAGE_LITTLEFS && defined(ESP32))
	 if( strlen( cwdName ) == 0 ){
	    dir = STORAGE_MANAGER.open( "/" );
	  } else {
	    dir = STORAGE_MANAGER.open( cwdName );
	  }
	  openD = true;
	  if( ! openD ) {
		client.print( F("550 Can't open directory ") ); client.println( cwdName );
	  }
#elif STORAGE_TYPE == STORAGE_SEEED_SD
	 if( strlen( cwdName ) == 0 ){
	  	  DEBUG_PRINT(F("cwdName forced -> "));
	  	  DEBUG_PRINTLN(cwdName );

	  	  FTP_DIR d = STORAGE_MANAGER.open( "/" );
		  dir=d;
	  } else {
		  DEBUG_PRINT(F("cwdName -> "));
		  DEBUG_PRINTLN(cwdName );

		  FTP_DIR d = STORAGE_MANAGER.open( cwdName );
		  dir=d;
	  }

	  openD = dir.isDirectory();

	  if( ! openD  ) {
		client.print( F("550 Can't open directory ") ); client.println( cwdName );
	  }
#elif STORAGE_TYPE == STORAGE_SPIFFS
  if( cwdName == nullptr || strcmp(cwdName, "/") == 0 ) {
	  DEBUG_PRINTLN(F("DIRECTORY / EXIST "));
#if ESP8266
	  dir = STORAGE_MANAGER.openDir( "/" );
#else
	  dir = STORAGE_MANAGER.open( "/" );
#endif
	  openD = true;

    } else {
    	openD = false;
    }
    if( ! openD ) {
      client.print( F("550 Can't open directory ") ); client.println( cwdName );
    }
#else
 if( strlen( cwdName ) == 0 ){
    openD = pdir->open( "/" );
  } else {
    openD = pdir->open( cwdName );
  }
  if( ! openD ) {
    client.print( F("550 Can't open directory ") ); client.println( cwdName );
  }
#endif
  return openD;
}

bool FtpServer::doRetrieve()
{
#if (FTP_SERVER_NETWORK_TYPE != NETWORK_WiFiS3 && FTP_SERVER_NETWORK_TYPE != NETWORK_WiFiNINA)
  // Query the connection once (WiFiS3 can answer differently to two calls in a row).
  // The client may close it as soon as it has the whole file (e.g. curl, which
  // knows the size from SIZE): that is a completed transfer, not an abort.
  if( ! data.connected())
  {
    if( bytesTransfered >= fileSize( file ))
    {
      closeTransfer();
      return false;
    }
    if( ! dataConnected())
    {
      file.close();
      return false;
    }
  }
#endif

  // Handle resume if REST was used
  if (restartPos > 0) {
      if (!file.seek(restartPos)) {
          client.println(F("450 Cannot seek to restart position."));
          closeTransfer();
          return false;
      }
      bytesTransfered = restartPos; // Adjust the transferred bytes
      restartPos = 0; // Reset after use
  }

#ifdef DYNAMIC_TRANSFER_BUFFER
  // Diagnostic log: show which buffer and size are being used
  DEBUG_PRINT(F("Buffer ptr -> "));
  DEBUG_PRINTLN((unsigned long)buf);
  DEBUG_PRINT(F("ftp_buf_size -> "));
  DEBUG_PRINTLN((unsigned long)ftp_buf_size);
  DEBUG_PRINT(F("Using fallback? -> "));
  DEBUG_PRINTLN(buf == fallbackBuf ? 1 : 0);
#endif

  // The unsent end of the last read goes first: a shut TCP window must not cost a card read per retry.
  if( retrTailLen > 0 )
  {
    const size_t w = writeData( retrTail, retrTailLen );
    retrTail += w;
    retrTailLen -= (uint16_t) w;
    bytesTransfered += w;
    if( w > 0 && FtpServer::_transferCallback ) {
      FtpServer::_transferCallback( FTP_DOWNLOAD, getFileName( &file ).c_str(), bytesTransfered );
    }
    return true;
  }

  // Offset by the file position mod 4, so whole sectors land 4-byte aligned after a REST to an
  // unaligned offset: an unaligned one costs ESP32 sdmmc_read_sectors() a 512 B DMA bounce buffer each.
  uint8_t* dst = buf + (bytesTransfered & 3);
//  int16_t nb = file.read( buf, FTP_BUF_SIZE );
#ifdef DYNAMIC_TRANSFER_BUFFER
	int16_t nb = file.read( dst, ftp_buf_size - 4 );
#else
	int16_t nb = file.read( dst, FTP_BUF_SIZE - 4 );
#endif

  if( nb > 0 )
  {
    // write() may not send everything in one call on some clients; capture return
    int32_t written = 0;
    written = writeData( dst, nb );

    DEBUG_PRINT(F("NB --> "));
    DEBUG_PRINTLN(nb);
    DEBUG_PRINT(F("WRITTEN --> "));
    DEBUG_PRINTLN(written);

    // A short or zero write is often a shut TCP window (the stack found no transmit buffer) that
    // reopens on its own. The rest goes out next round: a second write into a shut window blocks
    // as long as the first. FTP_TRANSFER_STALL_TIMEOUT_MS ends a peer that is really gone.
    if (written < 0) written = 0;
    if (written < nb) {
      retrTail = dst + written;
      retrTailLen = (uint16_t) (nb - written);
    }

    // Try to flush the socket where available (ESP8266-specific)
    #if defined(ESP8266)
      data.flush();
    #endif

    // Give the network stack a tiny moment to send data (avoid client timeouts)
    #if defined(ESP8266) || defined(ESP32)
      yield();
    #elif FTP_SERVER_NETWORK_TYPE != NETWORK_WiFiS3
      delay(1);
    #endif

    bytesTransfered += written;

#if (FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiS3 || FTP_SERVER_NETWORK_TYPE == NETWORK_WiFiNINA)
    if (written < nb && !data.connected()) {
      if( bytesTransfered >= fileSize( file )) {
        closeTransfer();
      } else {
        abortTransfer();
      }
      return false;
    }
#else
    // Log connection status after write to help diagnose intermittent disconnects
    DEBUG_PRINT(F("DATA CONNECTED AFTER WRITE -> "));
    DEBUG_PRINTLN(data.connected() ? 1 : 0);

    if (!data.connected()) {
      DEBUG_PRINTLN(F("Data socket closed by peer after write"));
      // complete only if the whole file was handed to the socket
      if( bytesTransfered >= fileSize( file )) {
        closeTransfer();
      } else {
        abortTransfer();
      }
      return false;
    }
#endif

	  // A stalled round must not look like a moving one to a watching app.
	  if (written > 0 && FtpServer::_transferCallback) {
		  FtpServer::_transferCallback(FTP_DOWNLOAD, getFileName(&file).c_str(), bytesTransfered);
	  }

// RoSchmi
#if STORAGE_TYPE != STORAGE_SEEED_SD
    return true;
#endif
  }
  // A read error or an early EOF is a short file: 426, never 226.
  if( nb < 0 || bytesTransfered < fileSize( file ))
  {
    abortTransfer();
    return false;
  }
  closeTransfer();
  return false;
}

bool FtpServer::doStore()
{
  int16_t na = data.available();
  if( na == 0 ) {
    if( data.connected()) {
      // Nothing received yet: go back to the main loop instead of blocking here.
      // Abort if the client keeps the data connection open without sending
      // (millisEndConnection - FTP_TIME_OUT = time of STOR or of the last data received).
      if( (int32_t)( millis() - ( millisEndConnection - 1000L * FTP_TIME_OUT )) > (int32_t)FTP_TRANSFER_STALL_TIMEOUT_MS ) {
        DEBUG_PRINTLN(F("Upload stalled: no data received, transfer aborted"));
        abortTransfer();
        return false;
      }
      return true;
    }
#if FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_SEEED_RTL8720DN
    else {
      data.stop();
      closeTransfer();
      return false;
    }
#else
    else {
      closeTransfer();
      return false;
    }
#endif
  }

//  if( na > FTP_BUF_SIZE ) {
//    na = FTP_BUF_SIZE;
//  }
#ifdef DYNAMIC_TRANSFER_BUFFER
	// Avoid signed/unsigned comparison: ensure na is positive then compare as size_t
	if( na > 0 && static_cast<size_t>(na) > ftp_buf_size ) {
		na = static_cast<int16_t>(ftp_buf_size);
	}
#else
	// FTP_BUF_SIZE is an int constant; still ensure na is positive before comparing
	if( na > 0 && na > FTP_BUF_SIZE ) {
		na = FTP_BUF_SIZE;
	}
#endif

  int16_t nb = data.read((uint8_t *) buf, na );
  int16_t rc = 0;
  if( nb > 0 )
  {
    millisEndConnection = millis() + 1000L * FTP_TIME_OUT; // data received: restart stall and idle timers
	    DEBUG_PRINT(F("NB -> "));
	    DEBUG_PRINTLN(nb);

    rc = file.write( buf, nb );
    DEBUG_PRINT(F("RC -> "));
    DEBUG_PRINTLN(rc);
    bytesTransfered += nb;

	  if (FtpServer::_transferCallback) {

		  FtpServer::_transferCallback(FTP_UPLOAD, getFileName(&file).c_str(), bytesTransfered);
	  }
  }
  if( nb < 0 || rc == nb  ) {
    return true;
  }
  client.println(F("552 Probably insufficient storage space") );
  file.close();
  data.stop();
  return false;
}

// Renders one LIST entry into `out` and returns the length the whole line needs, which may
// exceed `outSize` — the caller decides what a line too long for its buffer becomes, and it
// cannot decide that from a length already clamped to the buffer. Building the line before
// any of it is sent is what lets a caller resume a partial write: nine separate print()
// calls could not, and each of them burns the socket's whole write budget again when the
// peer's window is shut.
size_t generateFileLine(char* out, size_t outSize, bool isDirectory, const char* fn, unsigned long fz, const char* time, const char* user) {
	const int n = snprintf(out, outSize, "%s\t%s\t%lu\t%s\t%s\r\n",
			isDirectory ? "drwxrwsr-x\t2" : "-rw-rw-r--\t1",
			user, isDirectory ? 4096UL : fz, time, fn);
	return n < 0 ? 0 : (size_t) n;
}

// 1980-01-01T00:00Z, the earliest time a FAT entry holds. ESP-IDF builds getLastWrite() with
// mktime() from the FAT fields, so the comparison and gmtime_r() assume TZ is UTC.
static const time_t FAT_EARLIEST_TIME = 315532800;

#if defined(ESP32) || defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
//
// Formats printable String from a time_t timestamp
//
String makeDateTimeStrList(time_t ft, bool dateContracted = false)
{
  String tmp;
  // a buffer with enough space for the formats
  char buf[25];
  char *b = buf;

  // break down the provided file time
  struct tm _tm;
  gmtime_r(&ft, &_tm);

  if (dateContracted)
  {
    // "%Y%m%d%H%M%S", e.g. "20200517123400"
    strftime(b, sizeof(buf), "%Y%m%d%H%M%S", &_tm);
  }
  else
  {
    // "%h %d %H:%M", e.g. "May 17 12:34" for file dates of the current year
    // "%h %d  %Y"  , e.g. "May 17  2019" for file dates of any other years

    // just convert both ways, select later what's to be shown
    // buf becomes "May 17  2019May 17 12:34"
    strftime(b, sizeof(buf), "%h %d %H:%M%h %d  %Y", &_tm);

    // check for a year != year from now
    int fileYear = _tm.tm_year;
    time_t nowTime = time(nullptr);
    gmtime_r(&nowTime, &_tm);
    if (fileYear == _tm.tm_year)
    {
      // cut off 2nd half - year variant
      b[12] = '\0';
    }
    else
    {
      // skip 1st half - time variant
      b += 12;
    }
  }
  tmp = b;
  return tmp;
}

// https://files.stairways.com/other/ftp-list-specs-info.txt
size_t generateFileLine(char* out, size_t outSize, bool isDirectory, const char* fn, unsigned long fz, time_t time, const char* user) {
	return generateFileLine(out, outSize, isDirectory, fn, fz, makeDateTimeStrList(time).c_str(), user);
}
#endif

// Renders one listing entry into listLine. Callers hand over the values their storage
// backend exposes; the wire format is the backend-independent part.
// Takes what snprintf() reported and returns the length to send. A line longer than the buffer
// is truncated by snprintf without its CRLF, and a listing entry with no line ending merges into
// the next one at the client, so the ending is restored over the last two bytes.
uint16_t FtpServer::finishListLine(int rendered)
{
  listLineSent = 0;
  if( rendered <= 0 ) return 0;
  if( (size_t) rendered < sizeof( listLine )) return (uint16_t) rendered;
  listLine[ sizeof( listLine ) - 3 ] = '\r';
  listLine[ sizeof( listLine ) - 2 ] = '\n';
  listLine[ sizeof( listLine ) - 1 ] = '\0';
  return (uint16_t) ( sizeof( listLine ) - 1 );
}

// Renders one listing entry into listLine. Callers hand over the values their storage backend
// exposes; the wire format is the backend-independent part.
void FtpServer::buildListLine(bool isNlst, bool isDirectory, const char* fn, unsigned long fz, const char* time)
{
  const int n = isNlst ? snprintf( listLine, sizeof( listLine ), "%s\r\n", fn )
                       : (int) generateFileLine( listLine, sizeof( listLine ), isDirectory, fn, fz, time, this->user );
  listLineLen = finishListLine( n );
  DEBUG_PRINT( listLine );
}

#if defined(ESP32) || defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)   // where makeDateTimeStrList() exists
void FtpServer::buildListLine(bool isNlst, bool isDirectory, const char* fn, unsigned long fz, time_t time)
{
  buildListLine( isNlst, isDirectory, fn, fz, makeDateTimeStrList( time ).c_str());
}
#endif

void FtpServer::buildMlsdLine(bool isDirectory, const char* dtStr, unsigned long fz, const char* fn)
{
  // A null dtStr sends no Modify fact: RFC 3659 makes every fact optional.
  const int n = dtStr ? snprintf( listLine, sizeof( listLine ), "Type=%s;Modify=%s;Size=%lu; %s\r\n",
                                  isDirectory ? "dir" : "file", dtStr, fz, fn )
                      : snprintf( listLine, sizeof( listLine ), "Type=%s;Size=%lu; %s\r\n",
                                  isDirectory ? "dir" : "file", fz, fn );
  listLineLen = finishListLine( n );
  DEBUG_PRINT( listLine );
}

// The idle deadline and the stall window both run from the last byte sent.
void FtpServer::noteSent()
{
  millisEndConnection = millis() + 1000L * FTP_TIME_OUT;
  millisLastSend = millis();
}

size_t FtpServer::writeData(const uint8_t* p, size_t len)
{
  const size_t n = data.write( p, len );
  if( n > 0 )
    noteSent();
  return n;
}

bool FtpServer::sendListLine()
{
  if( listLineLen == 0 ) return true;
  listLineSent += (uint16_t) writeData((const uint8_t*) listLine + listLineSent,
                                       listLineLen - listLineSent );
  if( listLineSent < listLineLen ) return false;
  listLineLen = 0;
  listLineSent = 0;
  nbMatch ++;
  return true;
}

bool FtpServer::doList()
{
  if( ! dataConnected())
  {
#if STORAGE_TYPE != STORAGE_SPIFFS && STORAGE_TYPE != STORAGE_LITTLEFS && STORAGE_TYPE != STORAGE_SEEED_SD
    dir.close();
#endif
    return false;
  }

  // An entry already rendered owns this round: its directory slot is gone, so the
  // remainder has to go out before the cursor may move again.
  if( listLineLen > 0 && ! sendListLine()) return true;

  // Determine if current transfer is NLST (name list) so we only send filenames
  bool isNlst = (transferStage == FTP_Nlst);
#if STORAGE_TYPE == STORAGE_SPIFFS
	#if ESP8266
	  if( dir.next())
	#else
	  FTP_FILE fileDir = dir.openNextFile();
	  if( fileDir )
	#endif
	  {

#ifdef ESP8266
	  String fn = dir.fileName();
	  unsigned long fz = (unsigned long) dir.fileSize();
	  if (fn[0]=='/') { fn.remove(0, fn.lastIndexOf("/")+1); }
	  time_t time = dir.fileTime();
	  buildListLine( isNlst, false, fn.c_str(), fz, time );
#else
	  unsigned long fz = (unsigned long) fileDir.size();
	  const char* fnC = fileDir.name();
	  const char* fn;
	  if ( fnC[0] == '/' ) {
		  fn = &fnC[1];
	  }else{
		  fn = fnC;
	  }

	  time_t time = fileDir.getLastWrite();
	  buildListLine( isNlst, false, fn, fz, time );

#endif

    sendListLine();
    return true;
  }
#elif STORAGE_TYPE == STORAGE_LITTLEFS || STORAGE_TYPE == STORAGE_SEEED_SD || STORAGE_TYPE == STORAGE_FFAT
	#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
	  if( dir.next())
	#else
	#if STORAGE_TYPE == STORAGE_SEEED_SD
	  File fileDir = STORAGE_MANAGER.open(dir.name());
	  fileDir = dir.openNextFile();
#else
	  File fileDir = dir.openNextFile();
#endif
  if( fileDir )
#endif
  {

	#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
		unsigned long fz = (unsigned long) dir.fileSize();
//		  const char* fn = dir.fileName().c_str();
		String aza = dir.fileName();
		  const char* fn = aza.c_str(); //Serial.printf("test %s ", fn);

//		data.print( long( dir.fileSize()) );
//		data.print( F(",\t") );
//		data.println( dir.fileName() );
	#elif STORAGE_TYPE == STORAGE_SEEED_SD
		const char* fnC = fileDir.name();
		const char* fn;
		if ( fnC[0] == '/' ) {
			fn = &fnC[1];
		}else{
			fn = fnC;
		}
	unsigned long fz = fileDir.size();
	#else
		unsigned long fz = (unsigned long) fileDir.size();
		const char* fn = fileDir.name();

//		data.print( long( fileDir.size()) );
//		data.print( F("\t") );
//		data.println( fileDir.name() );

//		DEBUG_PRINT( long( fileDir.size()));
//		DEBUG_PRINT( F("\t") );
//		DEBUG_PRINTLN( fileDir.name() );
	#endif
	#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
		buildListLine( isNlst, dir.isDirectory(), fn, fz, dir.fileTime());
	#elif defined(ESP32)
		buildListLine( isNlst, fileDir.isDirectory(), fn, fz, fileDir.getLastWrite());
	#else
		buildListLine( isNlst, fileDir.isDirectory(), fn, fz, "Jan 01 00:00" );
	#endif
    sendListLine();
    return true;
  }
#elif STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC
	  FTP_FILE fileDir = dir.openNextFile();
	  if( fileDir )
	  {

		String fn = fileDir.name();
		if (fn[0]=='/') { fn.remove(0, fn.lastIndexOf("/")+1); }

#if STORAGE_TYPE == STORAGE_SD_MMC
		time_t time = fileDir.getLastWrite();
		buildListLine( isNlst, fileDir.isDirectory(), fn.c_str(), (unsigned long) fileDir.size(), time );
#else
		buildListLine( isNlst, fileDir.isDirectory(), fn.c_str(), (unsigned long) fileDir.size(), "Jan 01 00:00" );
#endif

		sendListLine();
		return true;
  }

#elif STORAGE_TYPE == STORAGE_FATFS
  if( dir.nextFile())
  {

		String fn = dir.fileName();
		if (fn[0]=='/') { fn.remove(0, fn.lastIndexOf("/")+1); }

	buildListLine( isNlst, dir.isDir(), fn.c_str(), (unsigned long) dir.fileSize(), "Jan 01 00:00" );

    sendListLine();
    return true;
  }
#else
  if( file.openNext( &dir, FTP_FILE_READ_ONLY ))
  {
	char nameBuf[ FTP_CWD_SIZE ];
	file.getName( nameBuf, sizeof( nameBuf ));
	buildListLine( isNlst, file.isDir(), nameBuf, (unsigned long) fileSize( file ), "Jan 01 00:00" );
    file.close();
    sendListLine();
    return true;
  }
#endif
  data.stop();
  client.print( F("226 ") ); client.print( nbMatch ); client.println( F(" matches total") );
#if STORAGE_TYPE != STORAGE_SPIFFS && STORAGE_TYPE != STORAGE_LITTLEFS && STORAGE_TYPE != STORAGE_SEEED_SD && STORAGE_TYPE != STORAGE_SEEED_SD
  dir.close();
#endif
  DEBUG_PRINTLN(F("All file read!!"));
  return false;
}

// Duplicate implementation removed here to avoid redefinition - the active doMlsd() implementation is the one earlier in this file.

bool FtpServer::doMlsd()
{
  if( ! dataConnected())
  {
#if STORAGE_TYPE != STORAGE_SPIFFS && STORAGE_TYPE != STORAGE_LITTLEFS && STORAGE_TYPE != STORAGE_SEEED_SD
  dir.close();
#endif
  	DEBUG_PRINTLN(F("Not connected!!"));
    return false;
  }
  // An entry already rendered owns this round: its directory slot is gone, so the
  // remainder has to go out before the cursor may move again.
  if( listLineLen > 0 && ! sendListLine()) return true;

  DEBUG_PRINTLN(F("Connected!!"));

#if STORAGE_TYPE == STORAGE_SPIFFS
	  DEBUG_PRINTLN(F("DIR MLSD "));
	#if ESP8266
	  if( dir.next())
	#else
	  File fileDir = dir.openNextFile();
	  if( fileDir )
	#endif
	  {
		  DEBUG_PRINTLN(F("DIR NEXT "));
		char dtStr[ 15 ];

		struct tm * timeinfo;

		#if ESP8266
			time_t time = dir.fileTime();
		#else
			time_t time = fileDir.getLastWrite();
		#endif

			timeinfo = localtime ( &time );

			// 2000 01 01 16 06 56

			strftime (dtStr,15,"%Y%m%d%H%M%S",timeinfo);


	#if ESP8266
		String fn = dir.fileName();
		fn.remove(0, fn.lastIndexOf("/")+1);
		unsigned long fz = dir.fileSize();
	#else
		String fn = fileDir.name();
		fn.remove(0, fn.lastIndexOf("/")+1);
		unsigned long fz = fileDir.size();
	#endif

		buildMlsdLine( false, dtStr, fz, fn.c_str());
		sendListLine();
		return true;
	  }
#elif STORAGE_TYPE == STORAGE_LITTLEFS || STORAGE_TYPE == STORAGE_SEEED_SD || STORAGE_TYPE == STORAGE_FFAT
	  DEBUG_PRINTLN(F("DIR MLSD "));
	#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
	  if( dir.next())
	#else
#if STORAGE_TYPE == STORAGE_SEEED_SD
	  File fileDir = STORAGE_MANAGER.open(dir.name());
	  fileDir = dir.openNextFile();
#else
	  File fileDir = dir.openNextFile();
#endif
  if( fileDir )
#endif
  {
		  DEBUG_PRINTLN(F("DIR NEXT "));
		char dtStr[ 15 ];

		#if STORAGE_TYPE == STORAGE_SEEED_SD
			strcpy(dtStr, "19700101000000");
		#else
			struct tm * timeinfo;
			#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
				time_t time = dir.fileTime();
			#else
				time_t time = fileDir.getLastWrite();
			#endif
			timeinfo = localtime ( &time );
			strftime (dtStr,15,"%Y%m%d%H%M%S",timeinfo);
		#endif

	#if defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)
		String fn = dir.fileName();
		unsigned long fz = dir.fileSize();
		bool isDirEntry = dir.isDirectory();
	#elif STORAGE_TYPE == STORAGE_SEEED_SD
		String fn = fileDir.name();
		fn.remove(0, strlen(dir.name()));
		if (fn[0]=='/') { fn.remove(0, fn.lastIndexOf("/")+1); }
		unsigned long fz = fileDir.size();
		bool isDirEntry = fileDir.isDirectory();
	#else
		String fn = fileDir.name();
		fn.remove(0, fn.lastIndexOf("/")+1);
		unsigned long fz = fileDir.size();
		bool isDirEntry = fileDir.isDirectory();
	#endif
		buildMlsdLine( isDirEntry, dtStr, fz, fn.c_str());
		sendListLine();
#if STORAGE_TYPE == STORAGE_SEEED_SD
		fileDir.close();
#endif
		return true;
  }
#elif STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC
	  DEBUG_PRINTLN(F("DIR MLSD "));
	  File fileDir = dir.openNextFile();
	  if( fileDir )
	  {
		  DEBUG_PRINTLN(F("DIR NEXT "));
		char dtStr[ 15 ];

#if STORAGE_TYPE == STORAGE_SD_MMC
		// RFC 3659 makes every fact optional: a time FAT cannot hold sends no Modify.
		const time_t time = fileDir.getLastWrite();
		const bool timed = time >= FAT_EARLIEST_TIME;
		if( timed ) {
			struct tm timeinfo;
			gmtime_r( &time, &timeinfo );
			strftime( dtStr, sizeof( dtStr ), "%Y%m%d%H%M%S", &timeinfo );
		}
#else
		const bool timed = true;
		strcpy(dtStr, "19700101000000");
#endif

		// Use fileDir.size() for file size and avoid redeclaring fz twice

		unsigned long fz = fileDir.size();
		String fn = fileDir.name();
		fn.remove(0, fn.lastIndexOf("/")+1);



		buildMlsdLine( fileDir.isDirectory(), timed ? dtStr : nullptr, fz, fn.c_str());
		sendListLine();
		return true;
	  }

#elif STORAGE_TYPE == STORAGE_FATFS
  if( dir.nextFile())
  {
    char dtStr[ 15 ];
    String fn = dir.fileName();
    buildMlsdLine( dir.isDir(), makeDateTimeStr( dtStr, dir.fileModDate(), dir.fileModTime()),
                   (unsigned long) dir.fileSize(), fn.c_str());
    sendListLine();
    return true;
  }
#else
  if( file.openNext( &dir, FTP_FILE_READ_ONLY ))
  {
    char dtStr[ 15 ];
    uint16_t filelwd, filelwt;
    bool gfmt = getFileModTime( & filelwd, & filelwt );
    DEBUG_PRINT(F("gfmt --> "));
    DEBUG_PRINTLN(gfmt);
    if( gfmt )
    {
		  char nameBuf[ FTP_CWD_SIZE ];
		  file.getName( nameBuf, sizeof( nameBuf ));
		  buildMlsdLine( file.isDir(), makeDateTimeStr( dtStr, filelwd, filelwt ),
		                 (unsigned long) fileSize( file ), nameBuf );
		  sendListLine();
    }
    file.close();
    return gfmt;
  }
#endif
  data.stop();
  client.println(F("226-options: -a -l") );
  client.print( F("226 ") ); client.print( nbMatch ); client.println( F(" matches total") );
#if STORAGE_TYPE != STORAGE_SPIFFS && STORAGE_TYPE != STORAGE_LITTLEFS && STORAGE_TYPE != STORAGE_SEEED_SD && STORAGE_TYPE != STORAGE_SEEED_SD
  dir.close();
#endif
  DEBUG_PRINTLN(F("All file read!!"));
  return false;
}


// Close the data connection once its pending bytes have had time to leave.
void FtpServer::closeData()
{
  // Flush pending data, then wait briefly to improve reliability
  #if defined(ESP8266)
    data.flush();
  #endif
  #if defined(ESP8266) || defined(ESP32)
    delay(20); // small grace period to let TCP finish sending
  #else
    delay(10);
  #endif

#if FTP_SERVER_NETWORK_TYPE == NETWORK_W5100
  // Ethernet library: stop() waits only 1 s for the client to close, then resets
  // the connection and the end of the file a slow client has not read yet is lost
  data.setConnectionTimeout( FTP_DATA_CLOSE_TIMEOUT_MS );
  data.stop();
  data.setConnectionTimeout( 1000 );
#else
  data.stop();
#endif
}

bool FtpServer::spaceKB( uint32_t & freeKB, uint32_t & capaKB )
{
#if STORAGE_TYPE == STORAGE_SD_MMC
  // One f_getfree for both figures. totalBytes() and usedBytes() read it once each and answer a
  // failure with 0, so a failed used read alone made the card read 100% free. "0:" is the drive
  // those two read.
  FATFS * fs;
  DWORD freeClusters;
  if( f_getfree( "0:", &freeClusters, &fs ) != FR_OK || fs->n_fatent < 3 ) return false;
#if FF_MAX_SS != FF_MIN_SS
  const uint64_t cluster = (uint64_t) fs->csize * fs->ssize;
#else
  const uint64_t cluster = (uint64_t) fs->csize * FF_MAX_SS;
#endif
  const uint64_t total = cluster * ( fs->n_fatent - 2 );
  const uint64_t avail = cluster * freeClusters;
  if( avail > total ) return false;
  capaKB = (uint32_t)( total >> 10 );
  freeKB = (uint32_t)( avail >> 10 );
  return true;
#else
  uint32_t capa = capacity();
  uint32_t avail = free();
  if( capa == 0 || avail > capa ) return false;   // a failed read
#if defined(FTP_SPACE_IN_BYTES)
  capa >>= 10;
  avail >>= 10;
#endif
  capaKB = capa;
  freeKB = avail;
  return true;
#endif
}

void FtpServer::closeTransfer()
{
  uint32_t deltaT = (int32_t) ( millis() - millisBeginTrans );

  // Capture filename before closing file to ensure callback gets valid name
  String fname = FtpServer::_transferCallback ? getFileName(&file) : String("");

  // Stop data connection and close file before sending response
  file.close();

  closeData();

  // The app pairs FTP_DOWNLOAD_START with this callback; an empty file or one done inside a
  // millisecond must close that pairing too, or the app holds what it took on START.
  // A listing has no START, so it has nothing to close.
  if (FtpServer::_transferCallback && (transferStage == FTP_Retrieve || transferStage == FTP_Store)) {
    FtpServer::_transferCallback(FTP_TRANSFER_STOP, fname.c_str(), bytesTransfered);
  }

  if( deltaT > 0 && bytesTransfered > 0 )
  {
	  DEBUG_PRINT( F(" Transfer completed in ") ); DEBUG_PRINT( deltaT ); DEBUG_PRINTLN( F(" ms, ") );
	  DEBUG_PRINT( bytesTransfered / deltaT ); DEBUG_PRINTLN( F(" kbytes/s") );

    client.println(F("226-File successfully transferred") );
    client.print( F("226 ") ); client.print( deltaT ); client.print( F(" ms, ") );
    client.print( bytesTransfered / deltaT ); client.println( F(" kbytes/s") );
  }
  else
    client.println(F("226 File successfully transferred") );
}

void FtpServer::abortTransfer()
{
  if( transferStage == FTP_Custom )        // caller-driven transfer: finishCustom owns onEnd + response
  {
    finishCustom( CustomTransfer::TR_ABORTED );
  }
  else if( transferStage != FTP_Close )
  {
	  if (FtpServer::_transferCallback && (transferStage == FTP_Retrieve || transferStage == FTP_Store)) {
		  FtpServer::_transferCallback(FTP_TRANSFER_ERROR, getFileName(&file).c_str(), bytesTransfered);
	  }

	  file.close();
#if STORAGE_TYPE != STORAGE_SPIFFS && STORAGE_TYPE != STORAGE_LITTLEFS && STORAGE_TYPE != STORAGE_SEEED_SD
    dir.close();
#endif
    client.println(F("426 Transfer aborted") );
    DEBUG_PRINTLN( F(" Transfer aborted!") );

    transferStage = FTP_Close;
  }
//  if( data.connected())
  data.stop(); 
  restartPos = 0; // Reset restart position on abort

}

// Read a char from client connected to ftp server
//
//  update cmdLine and command buffers, iCL and parameter pointers
//
//  return:
//    -2 if buffer cmdLine is full
//    -1 if line not completed
//     0 if empty line received
//    length of cmdLine (positive) if no empty line received 

int32_t FtpServer::readChar()
{
  int32_t rc = -1;

  while( client.available() && rc == -1 )
  {
    char c = client.read();
    DEBUG_PRINT("-");
    DEBUG_PRINT( c );

    // replace backslash (\) with slash to normalize path separators
    if( c == '\\' ) {
      c = '/';
    }
    if( c != '\r' ){
      if( c != '\n' )
      {
        if( iCL < FTP_CMD_SIZE - 1 )
          cmdLine[ iCL ++ ] = c;
        else
          rc = -2; //  Line too long
      }
      else
      {
        cmdLine[ iCL ] = 0;
        command[ 0 ] = 0;
        parameter = nullptr;
        // empty line?
        if( iCL == 0 )
          rc = 0;
        else
        {
          rc = iCL;
          // search for space between command and parameter
          parameter = strchr( cmdLine, ' ' );
          if( parameter != nullptr )
          {
            if( parameter - cmdLine > 4 )
              rc = -2; // Syntax error
            else
            {
              strncpy( command, cmdLine, parameter - cmdLine );
              command[ parameter - cmdLine ] = 0;
              while( * ( ++ parameter ) == ' ' )
                ;
            }
          }
          else if( strlen( cmdLine ) > 4 )
            rc = -2; // Syntax error.
          else
            strcpy( command, cmdLine );
          iCL = 0;
        }
      }
    }
    if( rc > 0 )
      for( uint8_t i = 0; i < strlen( command ); i ++ )
        command[ i ] = toupper( command[ i ] );
    if( rc == -2 )
    {
      iCL = 0;
      client.println(F("500 Syntax error"));
    }
  }
  return rc;
}

bool FtpServer::haveParameter()
{
  if( parameter != nullptr && strlen( parameter ) > 0 )
    return true;
  client.println(F("501 No file name") );
  return false;  
}

int utf8_strlen(const String& str)
{
    int c,i,ix,q;
    for (q=0, i=0, ix=str.length(); i < ix; i++, q++)
    {
        c = (unsigned char) str[i];
        if      (c>=0   && c<=127) i+=0;
        else if ((c & 0xE0) == 0xC0) i+=1;
        else if ((c & 0xF0) == 0xE0) i+=2;
        else if ((c & 0xF8) == 0xF0) i+=3;
        //else if (($c & 0xFC) == 0xF8) i+=4; // 111110bb //byte 5, unnecessary in 4 byte UTF-8
        //else if (($c & 0xFE) == 0xFC) i+=5; // 1111110b //byte 6, unnecessary in 4 byte UTF-8
        else return 0;//invalid utf8
    }
    return q;
}

//// ****** UTF8-Decoder: convert UTF8-string to extended ASCII *******
//static byte c1;  // Last character buffer
//
//// Convert a single Character from UTF8 to Extended ASCII
//// Return "0" if a byte has to be ignored
//byte utf8ascii(byte ascii) {
//    if ( ascii<128 )   // Standard ASCII-set 0..0x7F handling
//    {   c1=0;
//        return( ascii );
//    }
//
//    // get previous input
//    byte last = c1;   // get last char
//    c1=ascii;         // remember actual character
//
//    switch (last)     // conversion depending on first UTF8-character
//    {   case 0xC2: return  (ascii);  break;
//        case 0xC3: return  (ascii | 0xC0);  break;
//        case 0x82: if(ascii==0xAC) return(0x80);       // special case Euro-symbol
//    }
//
//    return  (0);                                     // otherwise: return zero, if character has to be ignored
//}
//
//// convert String object from UTF8 String to Extended ASCII
//String utf8ascii(String s)
//{
//        String r="";
//        char c;
//        for (int i=0; i<s.length(); i++)
//        {
//                c = utf8ascii(s.charAt(i));
//                if (c!=0) r+=c;
//        }
//        return r;
//}
//
//// In Place conversion UTF8-string to Extended ASCII (ASCII is shorter!)
//void utf8ascii(char* s)
//{
//        int k=0;
//        char c;
//        for (int i=0; i<strlen(s); i++)
//        {
//                c = utf8ascii(s[i]);
//                if (c!=0)
//                        s[k++]=c;
//        }
//        s[k]=0;
//}
//
//int utf8_strlen(const String& str)
//{
//	String ascii = utf8ascii(str);
//	return ascii.length();
//}
// Make complete path/name from cwdName and param
//
// 3 possible cases: param can be absolute path, relative path or only the name
//
// parameter:
//   fullName : where to store the path/name
//
// return:
//    true, if done

bool FtpServer::makePath( char * fullName, char * param )
{
  if( param == nullptr )
    param = parameter;
    
  // Root or empty?
  if( strcmp( param, "/" ) == 0 || strlen( param ) == 0 )
  {
    strcpy( fullName, "/" );
    return true;
  }

  // Use workingDir to account for modified ".."
  char workingDir[FTP_CWD_SIZE];
  strcpy( workingDir, cwdName );

  // Process any leading "../" sequences (including the single ".." case)
  // Each iteration removes one level from workingDir
  while ( (strncmp(param, "../", 3) == 0) || (strcmp(param, "..") == 0) )
  {
    // Remove trailing slash from workingDir if present (preserve the root)
    int len = strlen( workingDir );
    if (len > 1 && workingDir[len - 1] == '/' ) {
      workingDir[len - 1 ] = 0;
    }

    // Find the last slash to locate the parent level
    char *lastSlash = strrchr( workingDir, '/' );
    if( lastSlash != nullptr )
    {
      // If the only slash is the initial one, we're at the root
      if( lastSlash == workingDir )
      {
        workingDir[1] = '\0';  // Stay at "/"
      }
      else
      {
        *lastSlash = '\0';  // Remove the last component
      }
    }
    else
    {
      // Unexpected case: return to root
      strcpy( workingDir, "/" );
    }

    // Advance the pointer in the parameter:
    // If param is exactly "..", skip those 2 characters and exit the loop.
    if (strcmp(param, "..") == 0)
    {
      param += 2; // Skip ".."
      break;
    }
    else
    {
      // Otherwise, param starts with "../": skip the first 3 characters.
      param += 3;
    }
  }

  // Handle the "./" prefix
  if( strncmp( param, "./", 2 ) == 0 )
  {
    param += 2; // Skip "./"
    // If nothing remains after "./", return the updated workingDir
    if (*param == '\0')
    {
      strcpy( fullName, workingDir );
      return true;
    }
  }

  // If the path is relative, concatenate it with workingDir (updated by "../")
  if( param[0] != '/' )
  {
    strcpy( fullName, workingDir );
    if( fullName[ strlen(fullName) - 1 ] != '/' )
      strncat( fullName, "/", FTP_CWD_SIZE );
    strncat( fullName, param, FTP_CWD_SIZE );
  }
  else
    strcpy( fullName, param );

  // Remove any trailing slash if present (unless it's root)
  uint16_t strl = strlen( fullName ) - 1;
  if( fullName[strl] == '/' && strl > 1 )
    fullName[strl] = '\0';

  if( strlen( fullName ) >= FTP_CWD_SIZE )
  {
    client.println(F("500 Command line too long"));
    return false;
  }

#ifdef UTF8_SUPPORT
  DEBUG_PRINT(F("utf8_strlen"));
  DEBUG_PRINTLN(utf8_strlen(fullName));
  if (utf8_strlen(fullName) >= FILENAME_LENGTH) {
      client.println(F("553 File name not allowed. Too long."));
      return false;
  }
#else
  for( uint8_t i = 0; i < strlen(fullName); i++ )
  {
    if( !legalChar( fullName[i] ) )
    {
      client.println(F("553 File name not allowed"));
      return false;
    }
  }
  if (strlen(fullName) >= FILENAME_LENGTH)
  {
      client.println(F("553 File name not allowed. Too long."));
      return false;
  }
#endif

  return true;
}

bool FtpServer::makeExistsPath( char * path, char * param )
{
  if (path == nullptr) return false;
  path[0] = '\0';

  DEBUG_PRINT( F(" CWD PATH: cwdName -> ") );
  DEBUG_PRINT(cwdName );
  DEBUG_PRINT( F(" - param ") );
  if (param == nullptr) {
    DEBUG_PRINT( F("nullptr") );
  } else {
    DEBUG_PRINT(param );
  }
  DEBUG_PRINT( F(" - path ") );
  if (path[0] == 0) {
    DEBUG_PRINTLN(F("not set" )); 
  } else {
    DEBUG_PRINTLN(path );
  }
  if( ! makePath( path, param ))
    return false;
  // RoSchmi
  //#if STORAGE_TYPE == STORAGE_SPIFFS || STORAGE_TYPE == STORAGE_SD
#if (STORAGE_TYPE == STORAGE_SPIFFS || STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC  || STORAGE_TYPE == STORAGE_SEEED_SD)
  if (strcmp(path, "/") == 0)  return true;
#endif
  DEBUG_PRINT(F("PATH --> "));
  DEBUG_PRINT(path);
  if( exists( path )) {
	  DEBUG_PRINTLN(F(" ...EXIST!"));
    return true;
  }
  DEBUG_PRINTLN(F(" ...NOT EXIST!"));
  client.print(F("550 ")); client.print( path ); client.println( F(" not found.") );
  return false;
}

// Calculate year, month, day, hour, minute and second
//   from first parameter sent by MDTM command (YYYYMMDDHHMMSS)
// Accept longer parameter YYYYMMDDHHMMSSmmm where mmm are milliseconds
//   but don't take in account additional digits
//
// parameters:
//   dt: 15 length string for 14 digits and terminator
//   pyear, pmonth, pday, phour, pminute and psecond: pointer of
//     variables where to store data
//
// return:
//    0 if parameter is not YYYYMMDDHHMMSS
//    length of parameter + space
//
// Date/time are expressed as a 14 digits long string
//   terminated by a space and followed by name of file

uint8_t FtpServer::getDateTime( char * dt, uint16_t * pyear, uint8_t * pmonth, uint8_t * pday,
                                uint8_t * phour, uint8_t * pminute, uint8_t * psecond )
{
  uint8_t i;
  dt[ 0 ] = 0;
  if( strlen( parameter ) < 15 ) //|| parameter[ 14 ] != ' ' )
    return 0;
  for( i = 0; i < 14; i ++ )
    if( !isdigit( parameter[ i ]))
      return 0;
  for( i = 14; i < 18; i ++ )
    if( parameter[ i ] == ' ' )
      break;
    else if( ! isdigit( parameter[ i ]))
      return 0;
  if( i == 18 )
    return 0;
  i ++ ;
  
  strncpy( dt, parameter, 14 );
  dt[ 14 ] = 0;
  * psecond = atoi( dt + 12 ); 
  dt[ 12 ] = 0;
  * pminute = atoi( dt + 10 );
  dt[ 10 ] = 0;
  * phour = atoi( dt + 8 );
  dt[ 8 ] = 0;
  * pday = atoi( dt + 6 );
  dt[ 6 ] = 0 ;
  * pmonth = atoi( dt + 4 );
  dt[ 4 ] = 0 ;
  * pyear = atoi( dt );
  strncpy( dt, parameter, 14 );
  DEBUG_PRINT( F(" Modification time: ") ); DEBUG_PRINT( * pyear ); DEBUG_PRINT( F("/") ); DEBUG_PRINT( int(* pmonth) ); DEBUG_PRINT( F("/") ); DEBUG_PRINT( int(* pday) );
  DEBUG_PRINT( F(" ") ); DEBUG_PRINT( int(* phour) ); DEBUG_PRINT( F(":") ); DEBUG_PRINT( int(* pminute) ); DEBUG_PRINT( F(":") ); DEBUG_PRINT( int(* psecond) );
  DEBUG_PRINT( F(" of file: ") ); DEBUG_PRINTLN( (char *) ( parameter + i ) );

  return i;
}

// Create string YYYYMMDDHHMMSS from date and time
//
// parameters:
//    date, time 
//    tstr: where to store the string. Must be at least 15 characters long
//
// return:
//    pointer to tstr

char * FtpServer::makeDateTimeStr( char * tstr, uint16_t date, uint16_t time )
{
  sprintf( tstr, "%04u%02u%02u%02u%02u%02u",
           (( date & 0xFE00 ) >> 9 ) + 1980, ( date & 0x01E0 ) >> 5, date & 0x001F,
           ( time & 0xF800 ) >> 11, ( time & 0x07E0 ) >> 5, ( time & 0x001F ) << 1 );            
  return tstr;
}


uint32_t FtpServer::fileSize( FTP_FILE & file ) {
#if (STORAGE_TYPE == STORAGE_SDFAT2 || STORAGE_TYPE == STORAGE_SPIFFS || STORAGE_TYPE == STORAGE_LITTLEFS || STORAGE_TYPE == STORAGE_FFAT || STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC || STORAGE_TYPE == STORAGE_SEEED_SD)
	return file.size();
#else
	return file.fileSize();
#endif
}

#if (STORAGE_TYPE == STORAGE_SEEED_SD)
  bool FtpServer::openFile( char path[ FTP_CWD_SIZE ], int readTypeInt ){
    DEBUG_PRINT(F("File to open ") );
    DEBUG_PRINT( path );
    DEBUG_PRINT(F(" readType ") );
    DEBUG_PRINTLN(readTypeInt);

	// Map FTP readTypeInt explicitly to storage open modes.
	// FTP_FILE_READ should open for read only. Other FTP modes (APPE/STOR) should map to write/append as appropriate.
	uint8_t openMode = (uint8_t)readTypeInt;
	#if defined(FTP_FILE_READ) && defined(FTP_FILE_WRITE_APPEND) && defined(FTP_FILE_WRITE_CREATE)
	if (readTypeInt == FTP_FILE_READ) {
		openMode = FTP_FILE_READ;
	} else if (readTypeInt == FTP_FILE_WRITE_APPEND) {
		// APPE: append to existing file (preserve append behavior)
		openMode = FTP_FILE_WRITE_APPEND; // underlying FTP_FILE_WRITE_APPEND may include append flag where appropriate
	} else if (readTypeInt == FTP_FILE_WRITE_CREATE) {
		// STOR: create/overwrite; use FTP_FILE_WRITE_CREATE (caller removes file before opening if needed)
		openMode = FTP_FILE_WRITE_CREATE;
    } else {
		// fallback: use provided numeric mode
		openMode = (uint8_t)readTypeInt;
    }
	#else
	// If FTP constants aren't available, keep previous simple mapping but avoid forcing append on reads
	openMode = (readTypeInt == 0x01) ? FILE_READ : FILE_WRITE;
	#endif

	file = STORAGE_MANAGER.open( path, openMode );
	if (!file) { // && readTypeInt[0]==FTP_FILE_READ) {
      return false;
    } else {
		// Defensive: if opened in read mode, ensure pointer is at beginning
		if (openMode == FTP_FILE_READ) {
			// Some underlying FILE_WRITE_APPEND definitions include O_APPEND; ensure we're at start
			file.seek(0);
		}
		DEBUG_PRINTLN(F("TRUE"));

      return true;
    }
}
#elif ((STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC) && defined(ESP8266))// FTP_SERVER_NETWORK_TYPE_SELECTED == NETWORK_ESP8266_242)
  bool FtpServer::openFile( char path[ FTP_CWD_SIZE ], int readTypeInt ){
    DEBUG_PRINT(F("File to open ") );
    DEBUG_PRINT( path );
    DEBUG_PRINT(F(" readType ") );
    DEBUG_PRINTLN(readTypeInt);

	// Map FTP readTypeInt explicitly to storage open modes for ESP8266 SD variants.
	uint8_t openMode = (uint8_t)readTypeInt;
	#if defined(FTP_FILE_READ) && defined(FTP_FILE_WRITE_APPEND) && defined(FTP_FILE_WRITE_CREATE)
	if (readTypeInt == FTP_FILE_READ) {
		openMode = FTP_FILE_READ;
	} else if (readTypeInt == FTP_FILE_WRITE_APPEND) {
		openMode = FTP_FILE_WRITE_APPEND; // append behavior for APPE
	} else if (readTypeInt == FTP_FILE_WRITE_CREATE) {
		openMode = FTP_FILE_WRITE_CREATE; // create/overwrite for STOR
    } else {
		openMode = (uint8_t)readTypeInt;
    }
	#else
	openMode = (readTypeInt == 0x01) ? FTP_FILE_READ : FILE_WRITE;
	#endif

	file = STORAGE_MANAGER.open( path, openMode );
	if (!file) { // && readTypeInt[0]==FTP_FILE_READ) {
      return false;
    } else {
		// Defensive: ensure file pointer at start when opened for read
#if defined(FTP_FILE_READ)
    	if (openMode == FTP_FILE_READ) {
#else
    	if (openMode == FILE_READ) {
#endif
    		file.seek(0);
		}
		DEBUG_PRINTLN(F("TRUE"));

      return true;
    }
}
#elif (STORAGE_TYPE == STORAGE_SPIFFS || STORAGE_TYPE == STORAGE_LITTLEFS || STORAGE_TYPE == STORAGE_FFAT )
  bool FtpServer::openFile( const char * path, const char * readType ) {
  		DEBUG_PRINT(F("File to open ") );
  		DEBUG_PRINT( path );
  		DEBUG_PRINT(F(" readType ") );
  		DEBUG_PRINTLN(readType);
  		file = STORAGE_MANAGER.open( path, readType );
  		if (!file && readType[0]=='r') {
  			return false;
  		}else{
			// Defensive: if opened with 'r' ensure pointer at start
			if (readType && readType[0] == 'r') {
				file.seek(0);
			}
			DEBUG_PRINTLN(F("TRUE"));

  			return true;
  		}
  }
#elif STORAGE_TYPE <= STORAGE_SDFAT2 || STORAGE_TYPE == STORAGE_SPIFM || ((STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC) && ARDUINO_ARCH_SAMD)
  bool FtpServer::openFile( char path[ FTP_CWD_SIZE ], int readTypeInt ){
		DEBUG_PRINT(F("File to open ") );
		DEBUG_PRINT( path );
		DEBUG_PRINT(F(" readType ") );
		DEBUG_PRINTLN(readTypeInt);

		file = STORAGE_MANAGER.open( path, readTypeInt );
		if (!file) {
			return false;
		}else{
			// Defensive: if numeric mode indicates FTP_FILE_READ ensure pointer at start
			if (readTypeInt == FTP_FILE_READ) {
				file.seek(0);
			}
			DEBUG_PRINTLN(F("TRUE"));

			return true;
		}
}

#else
  bool FtpServer::openFile( char path[ FTP_CWD_SIZE ], const char * readType ) {
		DEBUG_PRINT(F("File to open ")) ;
		DEBUG_PRINT( path );
		DEBUG_PRINT(F(" readType ")) ;
		DEBUG_PRINTLN(readType);
#if (STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC)
		// SD library expects numeric mode (uint8_t) on non-ESP32 or string mode on ESP32. Map 'r', 'a', 'w' properly.
		auto mode = (readType && readType[0] == 'r') ? FTP_FILE_READ : ((readType && readType[0] == 'a') ? FTP_FILE_WRITE_APPEND : FTP_FILE_WRITE_CREATE);
		file = STORAGE_MANAGER.open( path, mode );
		if (file && readType && readType[0] == 'r') {
			file.seek(0);
		}
#else
		file = STORAGE_MANAGER.open( path, readType );
		if (file && readType && readType[0] == 'r') {
			file.seek(0);
		}
#endif
		if (!file && readType[0]=='r') {
			return false;
		}else{
			DEBUG_PRINTLN(F("TRUE"));

			return true;
		}
  }

	#ifndef ESP32
	  // --- Add numeric-mode overloads to match header declarations ---
	  bool FtpServer::openFile( char path[ FTP_CWD_SIZE ], uint8_t readType ) {
	    return openFile((const char*)path, readType);
	  }

	  bool FtpServer::openFile( const char * path, uint8_t readType ) {
	    DEBUG_PRINT(F("File to open (numeric mode) ")) ;
	    DEBUG_PRINT( path );
	    DEBUG_PRINT(F(" mode: ")) ;
	    DEBUG_PRINTLN(readType);

	#if (defined(STORAGE_MANAGER) && (STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC || STORAGE_TYPE == STORAGE_SDFAT1 || STORAGE_TYPE == STORAGE_SDFAT2))
	    // SD-like API expects numeric mode
	    file = STORAGE_MANAGER.open( path, readType );
	    if (!file && readType == FTP_FILE_READ) {
	      return false;
	    }
	    // Defensive: ensure pointer at start for read
	    if (file && readType == FTP_FILE_READ) {
	      file.seek(0);
	    }
	    DEBUG_PRINTLN(F("TRUE"));
	    return true;
	#else
	    // Fallback: try to map numeric modes to string modes and call existing const char* implementation
	    const char * sMode = (readType == FTP_FILE_READ) ? "r" : "w";
	    return openFile(path, sMode);
	#endif
	  }
	#endif
#endif

// Return true if path points to a directory
bool FtpServer::isDir( char * path )
{
#if (STORAGE_TYPE == STORAGE_LITTLEFS && (defined(ESP8266) || defined(ARDUINO_ARCH_RP2040)))
	  FTP_DIR dir;
	  bool res;
	  dir = STORAGE_MANAGER.openDir( path );

	  res = true;
  	  return res;

	  #elif STORAGE_TYPE == STORAGE_SPIFFS
	if (strcmp(path, "/") == 0)  { return true; }
	return false; // no directory support
#elif STORAGE_TYPE == STORAGE_SEEED_SD || STORAGE_TYPE == STORAGE_FFAT || (STORAGE_TYPE == STORAGE_LITTLEFS && defined(ESP32))
	  FTP_DIR dir;
	  bool res;
	  dir = STORAGE_MANAGER.open( path );

	  res = dir.isDirectory();
	  dir.close();
	  return res;
#elif STORAGE_TYPE == STORAGE_FATFS
  return STORAGE_MANAGER.isDir( path );
#elif STORAGE_TYPE == STORAGE_SDFAT1 || STORAGE_TYPE == STORAGE_SDFAT2
  if (strcmp(path, "/") == 0)  { return true; }
  if( ! openFile( path, FTP_FILE_READ )) {
      return false;
    }
  bool res = file.isDir();
  file.close();
  return res;
#else
  bool res;
  if (strcmp(path, "/") == 0) return true;
  if( ! openFile( path, FTP_FILE_READ )) {
    return false;
  }
#if STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC
  res = file.isDirectory();
#else
  res = file.isDir();
#endif
  file.close();
  return res;
#endif
}

bool FtpServer::timeStamp( char * path, uint16_t year, uint8_t month, uint8_t day,
                           uint8_t hour, uint8_t minute, uint8_t second )
{
#if STORAGE_TYPE == STORAGE_SPIFFS || STORAGE_TYPE == STORAGE_LITTLEFS  || STORAGE_TYPE == STORAGE_FFAT || STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC || STORAGE_TYPE == STORAGE_SEEED_SD
//	struct tm tmDate = { second, minute, hour, day, month, year };
//    time_t rawtime = mktime(&tmDate);

    return true;
	// setTime(rawtime);
	// SPIFFS USE time() call
//  return STORAGE_MANAGER.timeStamp( path, year, month, day, hour, minute, second );
#elif STORAGE_TYPE == STORAGE_FATFS
  return STORAGE_MANAGER.timeStamp( path, year, month, day, hour, minute, second );
#else
  FTP_FILE file;
  bool res;

  if( ! openFile( path, FTP_FILE_READ_WRITE ))
    return false;
  res = file.timestamp( T_WRITE, year, month, day, hour, minute, second );
  file.close();
  return res;
#endif
}
                        
bool FtpServer::getFileModTime( char * path, uint16_t * pdate, uint16_t * ptime )
{
#if STORAGE_TYPE == STORAGE_FATFS
  return STORAGE_MANAGER.getFileModTime( path, pdate, ptime );
#else
//  FTP_FILE file;
  bool res;

  if( ! openFile( path, FTP_FILE_READ )) {
    return false;
  }
  res = getFileModTime( pdate, ptime );
  file.close();
  return res;
#endif
}

// Assume SD library is SdFat (or family) and file is open
                        
#if STORAGE_TYPE != STORAGE_FATFS
bool FtpServer::getFileModTime( uint16_t * pdate, uint16_t * ptime )
{
#if STORAGE_TYPE == STORAGE_SDFAT1
  dir_t d;

  if( ! file.dirEntry( & d ))
    return false;
  * pdate = d.lastWriteDate;
  * ptime = d.lastWriteTime;
  return true;
#elif STORAGE_TYPE == STORAGE_SDFAT2 || STORAGE_TYPE == STORAGE_SPIFM
  return file.getModifyDateTime( pdate, ptime );
#elif STORAGE_TYPE == STORAGE_SD_MMC
  const time_t time = file.getLastWrite();
  if( time < FAT_EARLIEST_TIME )
    return false;
  struct tm timeinfo;
  gmtime_r( &time, &timeinfo );
  * pdate = (uint16_t)( (( timeinfo.tm_year - 80 ) << 9 ) | (( timeinfo.tm_mon + 1 ) << 5 ) | timeinfo.tm_mday );
  * ptime = (uint16_t)( ( timeinfo.tm_hour << 11 ) | ( timeinfo.tm_min << 5 ) | ( timeinfo.tm_sec >> 1 ));
  return true;
#else
  (void)pdate;
  (void)ptime;
  return true;
#endif
}
#endif

#if (STORAGE_TYPE == STORAGE_SD || STORAGE_TYPE == STORAGE_SD_MMC) && !defined(ESP32)
  bool     FtpServer::rename( const char * path, const char * newpath ){

		FTP_FILE myFileIn = STORAGE_MANAGER.open(path, FTP_FILE_READ);
		FTP_FILE myFileOut = STORAGE_MANAGER.open(newpath, FTP_FILE_WRITE_CREATE);

		if(myFileOut) {
			while (myFileIn.available() > 0)
			      {
//			        int i = myFileIn.readBytes((char*)buf, FTP_BUF_SIZE);
#ifdef DYNAMIC_TRANSFER_BUFFER
				int i = myFileIn.readBytes((char*)buf, ftp_buf_size);
#else
				int i = myFileIn.readBytes((char*)buf, FTP_BUF_SIZE);
#endif

			        myFileOut.write(buf, i);
			      }
			      // done, close the destination file
				myFileOut.close();
				myFileOut = STORAGE_MANAGER.open(newpath, FTP_FILE_READ);

		}
		bool operation = false;

		DEBUG_PRINT(F("RENAME --> "));
		DEBUG_PRINT(myFileIn.size());
		DEBUG_PRINT(F(" size "));
		DEBUG_PRINTLN(myFileOut.size());

		if (myFileIn.size() == myFileOut.size()) {
			operation = true;
		}


		if (!operation) return operation;

		myFileIn.close();
		myFileOut.close();

		return remove( path );
  };
#endif
