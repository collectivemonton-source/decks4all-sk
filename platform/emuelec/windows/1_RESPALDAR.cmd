@echo off
rem Pide permiso de administrador y corre el script de al lado
powershell -NoProfile -Command "Start-Process powershell -Verb RunAs -ArgumentList '-NoProfile -ExecutionPolicy Bypass -File \"%~dp0scripts\1_RESPALDAR.ps1\"'"
