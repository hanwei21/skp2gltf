@echo off
rem Drag & drop .skp files (or folders) onto this script to convert them to .glb next to the source files.
"%~dp0skp2gltf.exe" %* --pause
