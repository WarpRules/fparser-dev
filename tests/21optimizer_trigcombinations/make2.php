<?php

$funcs = explode('/', 'sin/sinh/cos/cosh/tan/tanh/exp');

$count=1;
foreach($funcs as $fun1)
foreach($funcs as $fun2)
for($b=1; $b<=2; ++$b)
for($e=1; $e<=2; ++$e)
for($c=-2; $c<=2; ++$c)
for($f=-2; $f<=2; ++$f)
for($o=0; $o<2; ++$o)
{
  if($o == 0 && $b == 1 && $c == 1 && $e == 1 && $f == 1)
  {
    continue;
  }

  $exprf = "{$fun1}(x^$b)^$c" . ($o ? '*' : '+')
         . "{$fun2}(x^$e)^$f";
  $pow = function($s,$e) { return $e==1 ? $s : "fp_pow($s,$e)"; };
  $exprc = $pow("fp_{$fun1}(".$pow('x',$b).")", $c)
         . ($o ? '*' : '+')
         . $pow("fp_{$fun2}(".$pow('x',$e).")", $f);

  $s = "T=d\nV=x\nR=-4,4,0.49\nF={$exprf}\nC={$exprc}\n";
  file_put_contents($count, $s);
  ++$count;
}
